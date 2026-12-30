#include "ConstantMotion.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <string>

namespace {
  const char* repeatName(const MotionRepeat repeat)
  {
    return repeat == MotionRepeat::backAndForth ? "backAndForth" : "restart";
  }
}

ConstantMotion::ConstantMotion()
  : Component(ComponentType::constantMotion)
{
  loadVariable(m_spin);
  loadVariable(m_velocity);
  loadVariable(m_period);
  loadVariable(m_repeat);
}

glm::vec3 ConstantMotion::getSpin() const
{
  return m_spin.get();
}

void ConstantMotion::setSpin(const glm::vec3& spin)
{
  if (finiteCheck::isFinite(spin))
  {
    m_spin.set(spin);
  }
}

glm::vec3 ConstantMotion::getVelocity() const
{
  return m_velocity.get();
}

void ConstantMotion::setVelocity(const glm::vec3& velocity)
{
  if (finiteCheck::isFinite(velocity))
  {
    m_velocity.set(velocity);
  }
}

float ConstantMotion::getPeriod() const
{
  return m_period.get();
}

void ConstantMotion::setPeriod(const float period)
{
  if (finiteCheck::isFinite(period))
  {
    m_period.set(std::max(period, 0.0f));
  }
}

MotionRepeat ConstantMotion::getRepeat() const
{
  return m_repeat.get();
}

void ConstantMotion::setRepeat(const MotionRepeat repeat)
{
  m_repeat.set(repeat);
}

MotionSpec ConstantMotion::getMotion() const
{
  return { m_spin.get(), m_velocity.get(), m_period.get(), m_repeat.get() };
}

bool ConstantMotion::isMoving() const
{
  return m_spin.get() != glm::vec3(0) || m_velocity.get() != glm::vec3(0);
}

nlohmann::json ConstantMotion::serialize()
{
  const auto spin = m_spin.getInitialValue();
  const auto velocity = m_velocity.getInitialValue();

  return {
    { "type", "ConstantMotion" },
    { "spin", { spin.x, spin.y, spin.z } },
    { "velocity", { velocity.x, velocity.y, velocity.z } },
    { "period", m_period.getInitialValue() },
    { "repeat", repeatName(m_repeat.getInitialValue()) }
  };
}

void ConstantMotion::loadFromJSON(const nlohmann::json& componentData)
{
  constexpr auto skipped = componentField::NonNumber::skipped;

  if (const auto it = componentData.find("spin"); it != componentData.end())
  {
    setSpin(componentField::readVec3(*this, *it, "spin", getSpin(), skipped));
  }

  if (const auto it = componentData.find("velocity"); it != componentData.end())
  {
    setVelocity(componentField::readVec3(*this, *it, "velocity", getVelocity(), skipped));
  }

  if (const auto period = componentField::readOptionalFloat(*this, componentData, "period", getPeriod()))
  {
    setPeriod(*period);
  }

  if (const auto it = componentData.find("repeat"); it != componentData.end())
  {
    const auto name = it->is_string() ? it->get<std::string>() : std::string();
    if (name != "restart" && name != "backAndForth")
    {
      throw RefusedPayload("ConstantMotion: repeat is neither restart nor backAndForth");
    }

    setRepeat(name == "restart" ? MotionRepeat::restart : MotionRepeat::backAndForth);
  }
}

void ConstantMotion::pack(net::Message& message) const
{
  message.write(ComponentType::constantMotion);

  message.write(m_spin.get());
  message.write(m_velocity.get());
  message.write(m_period.get());
  message.write(m_repeat.get());
}

void ConstantMotion::unpack(net::MessageReader& messageReader)
{
  const auto spin = messageReader.read<glm::vec3>();
  const auto velocity = messageReader.read<glm::vec3>();
  const auto period = messageReader.read<float>();
  const auto repeat = messageReader.read<MotionRepeat>();

  componentField::requireFinite(spin, "ConstantMotion: non-finite spin");
  componentField::requireFinite(velocity, "ConstantMotion: non-finite velocity");
  componentField::requireFinite(period, "ConstantMotion: non-finite period");

  if (repeat > MotionRepeat::backAndForth)
  {
    throw RefusedPayload("ConstantMotion: a value is out of range");
  }

  setSpin(spin);
  setVelocity(velocity);
  setPeriod(period);
  setRepeat(repeat);
}
