#include "Script.h"
#include "../ObjectManager.h"
#include <utility>
#include <Protocol.h>

Script::Script()
  : Component(ComponentType::script)
{}

Script::Script(std::string className)
  : Component(ComponentType::script), m_className(std::move(className))
{}

std::string Script::getClassName() const
{
  return m_className;
}

void Script::setClassName(const std::string& className)
{
  if (m_className == className)
  {
    return;
  }

  m_className = className;
  ObjectManager::noteStructureChange();
}

bool Script::hasClassName(const std::string& className) const
{
  return m_className == className;
}

const nlohmann::json& Script::getFields() const
{
  return m_fields;
}

void Script::setFields(const nlohmann::json& fields)
{
  m_fields = fields;
}

nlohmann::json Script::serialize()
{
  nlohmann::json data = {
    { "type", "Script" },
    { "className", m_className },
    { "fields", m_fields }
  };

  return data;
}

void Script::loadFromJSON(const nlohmann::json& componentData)
{
  if (componentData.contains("className"))
  {
    setClassName(componentData.at("className").get<std::string>());
  }

  if (componentData.contains("fields"))
  {
    m_fields = componentData.at("fields");
  }
}

void Script::pack(net::Message& message) const
{
  message.write(ComponentType::script);

  message.writeString(m_className);

  message.writeString(m_fields.dump());
}

void Script::unpack(net::MessageReader& messageReader)
{
  auto fieldsStr = messageReader.readString();

  m_fields = nlohmann::json::parse(fieldsStr);
}
