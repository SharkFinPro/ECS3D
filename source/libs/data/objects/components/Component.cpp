#include "Component.h"

Component::Component(const ComponentType type, const ComponentType subType)
  : m_type(type), m_subType(subType)
{}

ComponentType Component::getSubType() const
{
  return m_subType;
}

ComponentType Component::getType() const
{
  return m_type;
}

ComponentType Component::getPackedType() const
{
  return m_subType == ComponentType::SubComponentType_none ? m_type : m_subType;
}

void Component::setOwner(Object* owner)
{
  m_owner = owner;
}

Object* Component::getOwner() const
{
  return m_owner;
}

bool Component::markedAsDeleted() const
{
  return m_shouldDelete;
}

void Component::markAsDeleted()
{
  m_shouldDelete = true;
}

bool Component::isStarted() const
{
  return m_isStarted;
}

void Component::start()
{
  m_isStarted = true;

  for (auto* variable : m_variables)
  {
    variable->start();
  }
}

void Component::stop()
{
  m_isStarted = false;

  for (auto* variable : m_variables)
  {
    variable->stop();
  }
}

void Component::loadVariable(ComponentVariableBase& variable)
{
  m_variables.emplace_back(&variable);
}
