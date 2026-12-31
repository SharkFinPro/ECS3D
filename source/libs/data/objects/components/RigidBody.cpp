#include "RigidBody.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>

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

  if (velocity != m_velocity.get())
  {
    wake();
  }

  m_velocity.set(velocity);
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

  if (angularVelocity != m_angularVelocity.get())
  {
    wake();
  }

  m_angularVelocity.set(angularVelocity);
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
  return m_falling;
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

bool RigidBody::isBouncedBack() const
{
  return m_bouncedBack;
}

void RigidBody::setBouncedBack(const bool bouncedBack)
{
  m_bouncedBack = bouncedBack;
}

void RigidBody::start()
{
  Component::start();
  m_lastSweep.reset();
}

void RigidBody::stop()
{
  Component::stop();
  m_lastSweep.reset();
}

nlohmann::json RigidBody::serialize()
{
  const auto velocity = m_velocity.getInitialValue();
  const auto angularVelocity = m_angularVelocity.getInitialValue();

  const nlohmann::json data = {
    { "type", "RigidBody" },
    { "velocity", { velocity.x, velocity.y, velocity.z } },
    { "angularVelocity", { angularVelocity.x, angularVelocity.y, angularVelocity.z } },
    { "friction", m_friction.getInitialValue() },
    { "doGravity", m_doGravity.getInitialValue() },
    { "gravity", m_gravity.getInitialValue() },
    { "mass", m_mass.getInitialValue() },
    { "linearDamping", m_linearDamping.getInitialValue() },
    { "angularDamping", m_angularDamping.getInitialValue() }
  };

  return data;
}

void RigidBody::loadFromJSON(const nlohmann::json& componentData)
{
  using componentField::readFloat;
  using componentField::readVec3;
  constexpr auto skipped = componentField::NonNumber::skipped;

  m_lastSweep.reset();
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

  componentField::requireFinite(velocity, "RigidBody: non-finite velocity");
  componentField::requireFinite(friction, "RigidBody: non-finite friction");
  componentField::requireFinite(gravity, "RigidBody: non-finite gravity");
  componentField::requireFinite(angularVelocity, "RigidBody: non-finite angularVelocity");
  componentField::requireFinite(mass, "RigidBody: non-finite mass");
  componentField::requireFinite(linearDamping, "RigidBody: non-finite linearDamping");
  componentField::requireFinite(angularDamping, "RigidBody: non-finite angularDamping");

  m_lastSweep.reset();
  setVelocity(velocity);
  setFriction(friction);
  setDoGravity(doGravity);
  setGravity(gravity);
  setAngularVelocity(angularVelocity);
  setMass(mass);
  setLinearDamping(linearDamping);
  setAngularDamping(angularDamping);
}
