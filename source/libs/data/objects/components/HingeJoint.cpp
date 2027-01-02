#include "HingeJoint.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <string>

namespace {
  // Shorter than this has no usable direction; the same floor applies to every path that can set the axis.
  constexpr float kMinAxisLength = 1e-6f;

  constexpr float kMaxLimit = 180.0f;

  // Scaled by the largest component first so a huge finite axis neither overflows the length nor normalizes to zero.
  [[nodiscard]] bool normalizeAxis(const glm::vec3& axis, glm::vec3& normalized)
  {
    if (!finiteCheck::isFinite(axis))
    {
      return false;
    }

    const float largest = std::max({ std::abs(axis.x), std::abs(axis.y), std::abs(axis.z) });
    if (largest == 0.0f)
    {
      return false;
    }

    const glm::vec3 scaled = axis / largest;
    const float scaledLength = glm::length(scaled);
    if (largest * scaledLength < kMinAxisLength)
    {
      return false;
    }

    // A unit axis is kept as it is: normalizing it again moves the last bits, so a view that unpacks it would differ.
    const bool isUnit = std::abs(largest * scaledLength - 1.0f) <= 1e-6f;
    normalized = isUnit ? axis : scaled / scaledLength;
    return finiteCheck::isFinite(normalized);
  }

  // Absent keeps the current value; an empty string is nil; anything else has to be a uuid.
  [[nodiscard]] bool readConnectedObject(const nlohmann::json& data, uuids::uuid& connectedObject)
  {
    const auto it = data.find("connectedObject");
    if (it == data.end())
    {
      return false;
    }

    if (!it->is_string())
    {
      throw RefusedPayload("HingeJoint: connectedObject is not a string");
    }

    const std::string text = it->get<std::string>();
    if (text.empty())
    {
      connectedObject = uuids::uuid{};
      return true;
    }

    const auto parsed = uuids::uuid::from_string(text);
    if (!parsed.has_value())
    {
      throw RefusedPayload("HingeJoint: connectedObject is not a uuid");
    }

    connectedObject = *parsed;
    return true;
  }
}

HingeJoint::HingeJoint()
  : Component(ComponentType::hingeJoint)
{
  loadVariable(m_connectedObject);
  loadVariable(m_anchor);
  loadVariable(m_axis);
  loadVariable(m_collideConnected);
  loadVariable(m_bearingDamping);
  loadVariable(m_limitsEnabled);
  loadVariable(m_lowerLimit);
  loadVariable(m_upperLimit);
}

uuids::uuid HingeJoint::getConnectedObject() const
{
  return m_connectedObject.get();
}

void HingeJoint::setConnectedObject(const uuids::uuid& connectedObject)
{
  m_connectedObject.set(connectedObject);
}

void HingeJoint::retargetConnectedObject(const std::unordered_map<uuids::uuid, uuids::uuid>& replacements)
{
  m_connectedObject.replace(replacements);
}

glm::vec3 HingeJoint::getAnchor() const
{
  return m_anchor.get();
}

void HingeJoint::setAnchor(const glm::vec3& anchor)
{
  if (!finiteCheck::isFinite(anchor))
  {
    return;
  }

  m_anchor.set(anchor);
}

glm::vec3 HingeJoint::getAxis() const
{
  return m_axis.get();
}

bool HingeJoint::acceptsAxis(const glm::vec3& axis)
{
  glm::vec3 normalized;

  return normalizeAxis(axis, normalized);
}

void HingeJoint::setAxis(const glm::vec3& axis)
{
  glm::vec3 normalized;
  if (!normalizeAxis(axis, normalized))
  {
    return;
  }

  m_axis.set(normalized);
}

bool HingeJoint::getCollideConnected() const
{
  return m_collideConnected.get();
}

void HingeJoint::setCollideConnected(const bool collideConnected)
{
  m_collideConnected.set(collideConnected);
}

float HingeJoint::getBearingDamping() const
{
  return m_bearingDamping.get();
}

void HingeJoint::setBearingDamping(const float bearingDamping)
{
  if (!finiteCheck::isFinite(bearingDamping))
  {
    return;
  }

  m_bearingDamping.set(std::max(bearingDamping, 0.0f));
}

bool HingeJoint::getLimitsEnabled() const
{
  return m_limitsEnabled.get();
}

void HingeJoint::setLimitsEnabled(const bool limitsEnabled)
{
  m_limitsEnabled.set(limitsEnabled);
}

float HingeJoint::getLowerLimit() const
{
  return m_lowerLimit.get();
}

void HingeJoint::setLowerLimit(const float lowerLimit)
{
  if (!finiteCheck::isFinite(lowerLimit))
  {
    return;
  }

  m_lowerLimit.set(std::clamp(lowerLimit, -kMaxLimit, kMaxLimit));
}

float HingeJoint::getUpperLimit() const
{
  return m_upperLimit.get();
}

void HingeJoint::setUpperLimit(const float upperLimit)
{
  if (!finiteCheck::isFinite(upperLimit))
  {
    return;
  }

  m_upperLimit.set(std::clamp(upperLimit, -kMaxLimit, kMaxLimit));
}

nlohmann::json HingeJoint::serialize()
{
  const auto connectedObject = m_connectedObject.getInitialValue();
  const auto anchor = m_anchor.getInitialValue();
  const auto axis = m_axis.getInitialValue();

  return {
    { "type", "HingeJoint" },
    { "connectedObject", connectedObject.is_nil() ? "" : uuids::to_string(connectedObject) },
    { "anchor", { anchor.x, anchor.y, anchor.z } },
    { "axis", { axis.x, axis.y, axis.z } },
    { "collideConnected", m_collideConnected.getInitialValue() },
    { "bearingDamping", m_bearingDamping.getInitialValue() },
    { "limitsEnabled", m_limitsEnabled.getInitialValue() },
    { "lowerLimit", m_lowerLimit.getInitialValue() },
    { "upperLimit", m_upperLimit.getInitialValue() }
  };
}

void HingeJoint::loadFromJSON(const nlohmann::json& componentData)
{
  using componentField::readFloat;
  using componentField::readVec3;
  constexpr auto skipped = componentField::NonNumber::skipped;

  // Parsed before anything is assigned, so a bad uuid leaves the component as it was.
  uuids::uuid connectedObject;
  if (readConnectedObject(componentData, connectedObject))
  {
    setConnectedObject(connectedObject);
  }

  if (const auto it = componentData.find("anchor"); it != componentData.end())
  {
    setAnchor(readVec3(*this, *it, "anchor", getAnchor(), skipped));
  }

  if (const auto it = componentData.find("axis"); it != componentData.end())
  {
    setAxis(readVec3(*this, *it, "axis", getAxis(), skipped));
  }

  if (const auto it = componentData.find("collideConnected"); it != componentData.end())
  {
    setCollideConnected(*it);
  }

  if (const auto it = componentData.find("bearingDamping"); it != componentData.end())
  {
    setBearingDamping(readFloat(*this, *it, "bearingDamping", getBearingDamping(), skipped));
  }

  if (const auto it = componentData.find("limitsEnabled"); it != componentData.end())
  {
    setLimitsEnabled(*it);
  }

  if (const auto it = componentData.find("lowerLimit"); it != componentData.end())
  {
    setLowerLimit(readFloat(*this, *it, "lowerLimit", getLowerLimit(), skipped));
  }

  if (const auto it = componentData.find("upperLimit"); it != componentData.end())
  {
    setUpperLimit(readFloat(*this, *it, "upperLimit", getUpperLimit(), skipped));
  }
}

void HingeJoint::pack(net::Message& message) const
{
  message.write(ComponentType::hingeJoint);

  message.write(m_connectedObject.get());
  message.write(m_anchor.get());
  message.write(m_axis.get());
  message.write(m_collideConnected.get());
  message.write(m_bearingDamping.get());
  message.write(m_limitsEnabled.get());
  message.write(m_lowerLimit.get());
  message.write(m_upperLimit.get());
}

void HingeJoint::unpack(net::MessageReader& messageReader)
{
  const auto connectedObject = messageReader.read<uuids::uuid>();
  const auto anchor = messageReader.read<glm::vec3>();
  const auto axis = messageReader.read<glm::vec3>();
  const auto collideConnected = messageReader.read<bool>();
  const auto bearingDamping = messageReader.read<float>();
  const auto limitsEnabled = messageReader.read<bool>();
  const auto lowerLimit = messageReader.read<float>();
  const auto upperLimit = messageReader.read<float>();

  if (!finiteCheck::isFinite(anchor))
  {
    throw RefusedPayload("HingeJoint: non-finite anchor");
  }

  glm::vec3 normalizedAxis;
  if (!normalizeAxis(axis, normalizedAxis))
  {
    throw RefusedPayload("HingeJoint: axis is zero or non-finite");
  }

  if (!finiteCheck::isFinite(bearingDamping))
  {
    throw RefusedPayload("HingeJoint: non-finite bearingDamping");
  }

  if (!finiteCheck::isFinite(lowerLimit) || !finiteCheck::isFinite(upperLimit))
  {
    throw RefusedPayload("HingeJoint: non-finite limit");
  }

  setConnectedObject(connectedObject);
  setAnchor(anchor);
  setAxis(normalizedAxis);
  setCollideConnected(collideConnected);
  setBearingDamping(bearingDamping);
  setLimitsEnabled(limitsEnabled);
  setLowerLimit(lowerLimit);
  setUpperLimit(upperLimit);
}
