#include "FixedJoint.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <string>

namespace {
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
      throw RefusedPayload("FixedJoint: connectedObject is not a string");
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
      throw RefusedPayload("FixedJoint: connectedObject is not a uuid");
    }

    connectedObject = *parsed;
    return true;
  }
}

FixedJoint::FixedJoint()
  : Component(ComponentType::fixedJoint)
{
  loadVariable(m_connectedObject);
  loadVariable(m_collideConnected);
}

uuids::uuid FixedJoint::getConnectedObject() const
{
  return m_connectedObject.get();
}

void FixedJoint::setConnectedObject(const uuids::uuid& connectedObject)
{
  m_connectedObject.set(connectedObject);
}

void FixedJoint::retargetConnectedObject(const std::unordered_map<uuids::uuid, uuids::uuid>& replacements)
{
  m_connectedObject.replace(replacements);
}

bool FixedJoint::getCollideConnected() const
{
  return m_collideConnected.get();
}

void FixedJoint::setCollideConnected(const bool collideConnected)
{
  m_collideConnected.set(collideConnected);
}

nlohmann::json FixedJoint::serialize()
{
  const auto connectedObject = m_connectedObject.getInitialValue();

  return {
    { "type", "FixedJoint" },
    { "connectedObject", connectedObject.is_nil() ? "" : uuids::to_string(connectedObject) },
    { "collideConnected", m_collideConnected.getInitialValue() }
  };
}

void FixedJoint::loadFromJSON(const nlohmann::json& componentData)
{
  // Parsed before anything is assigned, so a bad uuid leaves the component as it was.
  uuids::uuid connectedObject;
  if (readConnectedObject(componentData, connectedObject))
  {
    setConnectedObject(connectedObject);
  }

  if (const auto it = componentData.find("collideConnected"); it != componentData.end())
  {
    setCollideConnected(*it);
  }
}

void FixedJoint::pack(net::Message& message) const
{
  message.write(ComponentType::fixedJoint);

  message.write(m_connectedObject.get());
  message.write(m_collideConnected.get());
}

void FixedJoint::unpack(net::MessageReader& messageReader)
{
  const auto connectedObject = messageReader.read<uuids::uuid>();
  const auto collideConnected = messageReader.read<bool>();

  setConnectedObject(connectedObject);
  setCollideConnected(collideConnected);
}
