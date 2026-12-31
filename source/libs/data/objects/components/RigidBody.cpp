#include "RigidBody.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include "../Object.h"
#include <Log.h>
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <string>

namespace {
  // Zero or negative mass is no body at all - floored here so every path that can set mass (the setter,
  // loading a project, unpacking a replicated snapshot) shares one rule instead of each guarding it separately.
  constexpr float kMinMass = 0.001f;

  // False when nothing was stored, so the caller wakes a sleeper only for a change.
  bool storeDamping(ComponentVariable<float>& variable, const float damping)
  {
    if (!finiteCheck::isFinite(damping) || std::max(damping, 0.0f) == variable.get())
    {
      return false;
    }

    variable.set(std::max(damping, 0.0f));
    return true;
  }

  // Stores the lock and clears the velocity it now holds still. False when the lock did not change.
  bool storeLock(ComponentVariable<std::uint8_t>& lock, ComponentVariable<glm::vec3>& velocity, const std::uint8_t axes,
                 const bool kinematic)
  {
    const std::uint8_t locked = axes & axisLock::all;
    if (locked == lock.get())
    {
      return false;
    }

    lock.set(locked);
    if (!kinematic)
    {
      velocity.set(withoutAxes(velocity.get(), locked));
    }

    return true;
  }

  nlohmann::json axesToJSON(const std::uint8_t axes)
  {
    return { (axes & axisLock::x) != 0, (axes & axisLock::y) != 0, (axes & axisLock::z) != 0 };
  }

  // Nothing for an absent key, or for a value that is not three bools, which is skipped with a warning.
  std::optional<std::uint8_t> readAxes(const Component& component, const nlohmann::json& data, const char* key)
  {
    const auto it = data.find(key);
    if (it == data.end())
    {
      return std::nullopt;
    }

    if (it->is_array() && it->size() == 3 && it->at(0).is_boolean() && it->at(1).is_boolean() &&
        it->at(2).is_boolean())
    {
      return static_cast<std::uint8_t>((it->at(0).get<bool>() ? axisLock::x : 0) |
                                       (it->at(1).get<bool>() ? axisLock::y : 0) |
                                       (it->at(2).get<bool>() ? axisLock::z : 0));
    }

    const Object* owner = component.getOwner();
    const std::string subject = owner ? "Object '" + owner->getName() + "': " : "";
    Log::warn(LogCategory::assets, subject + "Rigid Body " + key + " is not three bools; keeping the current value.");

    return std::nullopt;
  }

  void requireAxes(const std::uint8_t axes)
  {
    if ((axes & ~axisLock::all) != 0)
    {
      throw RefusedPayload("RigidBody: locked axes outside x, y and z");
    }
  }
}

glm::vec3 withoutAxes(const glm::vec3& value, const std::uint8_t locked)
{
  return { (locked & axisLock::x) != 0 ? 0.0f : value.x,
           (locked & axisLock::y) != 0 ? 0.0f : value.y,
           (locked & axisLock::z) != 0 ? 0.0f : value.z };
}

RigidBody::RigidBody()
  : Component(ComponentType::rigidBody)
{
  loadVariable(m_velocity);
  loadVariable(m_friction);
  loadVariable(m_doGravity);
  loadVariable(m_gravity);
  loadVariable(m_angularVelocity);
  loadVariable(m_mass);
  loadVariable(m_linearDamping);
  loadVariable(m_angularDamping);
  loadVariable(m_lockedMovement);
  loadVariable(m_lockedRotation);
  loadVariable(m_centerOfMass);
  loadVariable(m_kinematic);
}

void RigidBody::addPendingForce(const glm::vec3& force, const glm::vec3& position, const ForceMode mode)
{
  m_pendingForces.push_back({ force, position, mode });
  wake();
}

const std::vector<RigidBody::PendingForce>& RigidBody::getPendingForces() const
{
  return m_pendingForces;
}

void RigidBody::clearPendingForces()
{
  m_pendingForces.clear();
}

glm::vec3 RigidBody::getVelocity() const
{
  return m_velocity.get();
}

void RigidBody::setVelocity(const glm::vec3& velocity)
{
  if (!finiteCheck::isFinite(velocity))
  {
    return;
  }

  const auto allowed = isKinematic() ? velocity : withoutAxes(velocity, getLockedMovement());
  if (allowed != m_velocity.get())
  {
    wake();
  }

  m_velocity.set(allowed);
}

glm::vec3 RigidBody::getAngularVelocity() const
{
  return m_angularVelocity.get();
}

void RigidBody::setAngularVelocity(const glm::vec3& angularVelocity)
{
  if (!finiteCheck::isFinite(angularVelocity))
  {
    return;
  }

  const auto allowed = isKinematic() ? angularVelocity : withoutAxes(angularVelocity, getLockedRotation());
  if (allowed != m_angularVelocity.get())
  {
    wake();
  }

  m_angularVelocity.set(allowed);
}

std::uint8_t RigidBody::getLockedMovement() const
{
  return m_lockedMovement.get();
}

void RigidBody::setLockedMovement(const std::uint8_t axes)
{
  if (storeLock(m_lockedMovement, m_velocity, axes, isKinematic()))
  {
    wake();
  }
}

std::uint8_t RigidBody::getLockedRotation() const
{
  return m_lockedRotation.get();
}

void RigidBody::setLockedRotation(const std::uint8_t axes)
{
  if (storeLock(m_lockedRotation, m_angularVelocity, axes, isKinematic()))
  {
    wake();
  }
}

bool RigidBody::isKinematic() const
{
  return m_kinematic.get();
}

void RigidBody::setKinematic(const bool kinematic)
{
  if (kinematic == m_kinematic.get())
  {
    return;
  }

  wake();
  m_kinematic.set(kinematic);
  m_kinematicStep.reset();
  // A step a sleeper was passed by is not one to catch up on once it is kinematic.
  m_skippedStep = m_skippedStep && !kinematic;

  if (!kinematic)
  {
    m_velocity.set(withoutAxes(m_velocity.get(), getLockedMovement()));
    m_angularVelocity.set(withoutAxes(m_angularVelocity.get(), getLockedRotation()));
  }
}

const std::optional<RigidBody::KinematicStep>& RigidBody::getKinematicStep() const
{
  return m_kinematicStep;
}

void RigidBody::setKinematicStep(const KinematicStep& step)
{
  m_kinematicStep = step;
}

bool RigidBody::isMovingKinematic() const
{
  return isKinematic() && m_kinematicStep &&
         (m_kinematicStep->motion != glm::vec3(0) || m_kinematicStep->turn != glm::vec3(0));
}

float RigidBody::getMass() const
{
  return m_mass.get();
}

void RigidBody::setMass(const float mass)
{
  if (!finiteCheck::isFinite(mass))
  {
    return;
  }

  if (std::max(mass, kMinMass) != m_mass.get())
  {
    wake();
  }

  m_mass.set(std::max(mass, kMinMass));
}

glm::vec3 RigidBody::getCenterOfMass() const
{
  return m_centerOfMass.get();
}

void RigidBody::setCenterOfMass(const glm::vec3& centerOfMass)
{
  if (!finiteCheck::isFinite(centerOfMass) || centerOfMass == m_centerOfMass.get())
  {
    return;
  }

  wake();
  m_centerOfMass.set(centerOfMass);
}

float RigidBody::getFriction() const
{
  return m_friction.get();
}

void RigidBody::setFriction(const float friction)
{
  if (!finiteCheck::isFinite(friction))
  {
    return;
  }

  m_friction.set(friction);
}

float RigidBody::getLinearDamping() const
{
  return m_linearDamping.get();
}

void RigidBody::setLinearDamping(const float damping)
{
  if (storeDamping(m_linearDamping, damping))
  {
    wake();
  }
}

float RigidBody::getAngularDamping() const
{
  return m_angularDamping.get();
}

void RigidBody::setAngularDamping(const float damping)
{
  if (storeDamping(m_angularDamping, damping))
  {
    wake();
  }
}

float RigidBody::getGravity() const
{
  return m_gravity.get();
}

void RigidBody::setGravity(const float gravity)
{
  if (!finiteCheck::isFinite(gravity))
  {
    return;
  }

  if (gravity != m_gravity.get())
  {
    wake();
  }

  m_gravity.set(gravity);
}

bool RigidBody::getDoGravity() const
{
  return m_doGravity.get();
}

void RigidBody::setDoGravity(const bool doGravity)
{
  if (doGravity != m_doGravity.get())
  {
    wake();
  }

  m_doGravity.set(doGravity);
}

bool RigidBody::isAsleep() const
{
  return m_asleep;
}

void RigidBody::sleep(const uint64_t transformStamp, const uint64_t group)
{
  m_asleep = true;
  m_sleepStamp = transformStamp;
  m_sleepGroup = group;
  m_velocity.set(glm::vec3(0));
  m_angularVelocity.set(glm::vec3(0));
}

void RigidBody::wake()
{
  if (!m_asleep)
  {
    return;
  }

  m_asleep = false;
  m_restTicks = 0;
}

uint64_t RigidBody::getSleepStamp() const
{
  return m_sleepStamp;
}

uint64_t RigidBody::getSleepGroup() const
{
  return m_sleepGroup;
}

void RigidBody::clearSleepGroup()
{
  m_sleepGroup = 0;
}

int RigidBody::getRestTicks() const
{
  return m_restTicks;
}

void RigidBody::setRestTicks(const int ticks)
{
  m_restTicks = ticks;
}

bool RigidBody::isSteady() const
{
  return m_steady;
}

void RigidBody::setSteady(const bool steady)
{
  m_steady = steady;
}

bool RigidBody::hasSkippedStep() const
{
  return m_skippedStep;
}

void RigidBody::setSkippedStep(const bool skipped)
{
  m_skippedStep = skipped;
}

bool RigidBody::isFalling() const
{
  return m_falling && !isKinematic();
}

void RigidBody::setFalling(const bool falling)
{
  m_falling = falling;
}

bool RigidBody::getNextFalling() const
{
  return m_nextFalling;
}

void RigidBody::setNextFalling(const bool nextFalling)
{
  m_nextFalling = nextFalling;
}

glm::vec3 RigidBody::getSupportNormal() const
{
  return m_supportNormal;
}

void RigidBody::setSupportNormal(const glm::vec3& supportNormal)
{
  m_supportNormal = supportNormal;
}

glm::vec3 RigidBody::getNextSupportNormal() const
{
  return m_nextSupportNormal;
}

void RigidBody::setNextSupportNormal(const glm::vec3& nextSupportNormal)
{
  m_nextSupportNormal = nextSupportNormal;
}

const std::optional<RigidBody::SweptMove>& RigidBody::getLastSweep() const
{
  return m_lastSweep;
}

void RigidBody::setLastSweep(const SweptMove& sweep)
{
  m_lastSweep = sweep;
}

void RigidBody::start()
{
  Component::start();
  m_lastSweep.reset();
  m_kinematicStep.reset();
}

void RigidBody::stop()
{
  Component::stop();
  m_lastSweep.reset();
  m_kinematicStep.reset();
}

nlohmann::json RigidBody::serialize()
{
  const auto velocity = m_velocity.getInitialValue();
  const auto angularVelocity = m_angularVelocity.getInitialValue();
  const auto centerOfMass = m_centerOfMass.getInitialValue();

  const nlohmann::json data = {
    { "type", "RigidBody" },
    { "velocity", { velocity.x, velocity.y, velocity.z } },
    { "angularVelocity", { angularVelocity.x, angularVelocity.y, angularVelocity.z } },
    { "friction", m_friction.getInitialValue() },
    { "doGravity", m_doGravity.getInitialValue() },
    { "gravity", m_gravity.getInitialValue() },
    { "mass", m_mass.getInitialValue() },
    { "linearDamping", m_linearDamping.getInitialValue() },
    { "angularDamping", m_angularDamping.getInitialValue() },
    { "lockedMovement", axesToJSON(m_lockedMovement.getInitialValue()) },
    { "lockedRotation", axesToJSON(m_lockedRotation.getInitialValue()) },
    { "centerOfMass", { centerOfMass.x, centerOfMass.y, centerOfMass.z } },
    { "kinematic", m_kinematic.getInitialValue() }
  };

  return data;
}

void RigidBody::loadFromJSON(const nlohmann::json& componentData)
{
  using componentField::readFloat;
  using componentField::readVec3;
  constexpr auto skipped = componentField::NonNumber::skipped;

  m_lastSweep.reset();

  // Before the locks and velocities, which it decides the filtering of.
  if (const auto it = componentData.find("kinematic"); it != componentData.end())
  {
    setKinematic(it->get<bool>());
  }

  // Before the velocities, which they filter.
  if (const auto axes = readAxes(*this, componentData, "lockedMovement"))
  {
    setLockedMovement(*axes);
  }

  if (const auto axes = readAxes(*this, componentData, "lockedRotation"))
  {
    setLockedRotation(*axes);
  }

  setVelocity(readVec3(*this, componentData.at("velocity"), "velocity", m_velocity.get(), skipped));
  setAngularVelocity(readVec3(*this, componentData.at("angularVelocity"), "angularVelocity", m_angularVelocity.get(),
                              skipped));
  setFriction(readFloat(*this, componentData.at("friction"), "friction", m_friction.get(), skipped));
  setDoGravity(componentData.at("doGravity"));
  setGravity(readFloat(*this, componentData.at("gravity"), "gravity", m_gravity.get(), skipped));
  setMass(readFloat(*this, componentData.at("mass"), "mass", m_mass.get(), skipped));

  if (const auto damping = componentField::readOptionalFloat(*this, componentData, "linearDamping",
                                                             getLinearDamping()))
  {
    setLinearDamping(*damping);
  }

  if (const auto damping = componentField::readOptionalFloat(*this, componentData, "angularDamping",
                                                             getAngularDamping()))
  {
    setAngularDamping(*damping);
  }

  if (const auto it = componentData.find("centerOfMass"); it != componentData.end())
  {
    setCenterOfMass(readVec3(*this, *it, "centerOfMass", getCenterOfMass(), skipped));
  }
}

void RigidBody::pack(net::Message& message) const
{
  message.write(ComponentType::rigidBody);

  message.write(m_velocity.get());
  message.write(m_friction.get());
  message.write(m_doGravity.get());
  message.write(m_gravity.get());
  message.write(m_angularVelocity.get());
  message.write(m_mass.get());
  message.write(m_linearDamping.get());
  message.write(m_angularDamping.get());
  message.write(m_lockedMovement.get());
  message.write(m_lockedRotation.get());
  message.write(m_centerOfMass.get());
  message.write(m_kinematic.get());
}

void RigidBody::unpack(net::MessageReader& messageReader)
{
  const auto velocity = messageReader.read<glm::vec3>();
  const auto friction = messageReader.read<float>();
  const auto doGravity = messageReader.read<bool>();
  const auto gravity = messageReader.read<float>();
  const auto angularVelocity = messageReader.read<glm::vec3>();
  const auto mass = messageReader.read<float>();
  const auto linearDamping = messageReader.read<float>();
  const auto angularDamping = messageReader.read<float>();
  const auto lockedMovement = messageReader.read<std::uint8_t>();
  const auto lockedRotation = messageReader.read<std::uint8_t>();
  const auto centerOfMass = messageReader.read<glm::vec3>();
  const auto kinematic = messageReader.read<bool>();

  requireAxes(lockedMovement);
  requireAxes(lockedRotation);
  componentField::requireFinite(velocity, "RigidBody: non-finite velocity");
  componentField::requireFinite(friction, "RigidBody: non-finite friction");
  componentField::requireFinite(gravity, "RigidBody: non-finite gravity");
  componentField::requireFinite(angularVelocity, "RigidBody: non-finite angularVelocity");
  componentField::requireFinite(mass, "RigidBody: non-finite mass");
  componentField::requireFinite(linearDamping, "RigidBody: non-finite linearDamping");
  componentField::requireFinite(angularDamping, "RigidBody: non-finite angularDamping");
  componentField::requireFinite(centerOfMass, "RigidBody: non-finite centerOfMass");

  m_lastSweep.reset();
  setKinematic(kinematic);
  setLockedMovement(lockedMovement);
  setLockedRotation(lockedRotation);
  setVelocity(velocity);
  setFriction(friction);
  setDoGravity(doGravity);
  setGravity(gravity);
  setAngularVelocity(angularVelocity);
  setMass(mass);
  setLinearDamping(linearDamping);
  setAngularDamping(angularDamping);
  setCenterOfMass(centerOfMass);
}
