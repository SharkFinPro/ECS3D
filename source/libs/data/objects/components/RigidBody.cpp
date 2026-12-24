#include "RigidBody.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>

namespace {
  // Zero or negative mass is no body at all - floored here so every path that can set mass (the setter,
  // loading a project, unpacking a replicated snapshot) shares one rule instead of each guarding it separately.
  constexpr float kMinMass = 0.001f;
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
    { "mass", m_mass.getInitialValue() }
  };

  return data;
}

void RigidBody::loadFromJSON(const nlohmann::json& componentData)
{
  m_lastSweep.reset();
  setVelocity(finiteCheck::readVec3OrNaN(componentData.at("velocity")));
  setAngularVelocity(finiteCheck::readVec3OrNaN(componentData.at("angularVelocity")));
  setFriction(finiteCheck::readFloatOrNaN(componentData.at("friction")));
  setDoGravity(componentData.at("doGravity"));
  setGravity(finiteCheck::readFloatOrNaN(componentData.at("gravity")));
  setMass(finiteCheck::readFloatOrNaN(componentData.at("mass")));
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
}

void RigidBody::unpack(net::MessageReader& messageReader)
{
  m_lastSweep.reset();

  // Each value is always read, even when its setter drops it, so the reader stays aligned.
  setVelocity(messageReader.read<glm::vec3>());
  setFriction(messageReader.read<float>());
  setDoGravity(messageReader.read<bool>());
  setGravity(messageReader.read<float>());
  setAngularVelocity(messageReader.read<glm::vec3>());
  setMass(messageReader.read<float>());
}
