#include "AttachedScripts.h"
#include <utility>

bool AttachedScripts::attach(const uuids::uuid& uuid, const std::string& className,
                             const ScriptInstanceHandle handle)
{
  return m_classesByUUID[uuid].try_emplace(className, Instance{ handle }).second;
}

bool AttachedScripts::detach(const uuids::uuid& uuid, const std::string& className)
{
  const auto it = m_classesByUUID.find(uuid);
  if (it == m_classesByUUID.end() || it->second.erase(className) == 0)
  {
    return false;
  }

  if (it->second.empty())
  {
    m_classesByUUID.erase(it);
  }

  return true;
}

void AttachedScripts::clear()
{
  m_classesByUUID.clear();
}

bool AttachedScripts::isAttached(const uuids::uuid& uuid, const std::string& className) const
{
  const auto it = m_classesByUUID.find(uuid);
  return it != m_classesByUUID.end() && it->second.contains(className);
}

AttachedScripts::Instance* AttachedScripts::instanceOf(const uuids::uuid& uuid, const std::string& className)
{
  return const_cast<Instance*>(std::as_const(*this).instanceOf(uuid, className));
}

const AttachedScripts::Instance* AttachedScripts::instanceOf(const uuids::uuid& uuid,
                                                             const std::string& className) const
{
  const auto classes = m_classesByUUID.find(uuid);
  if (classes == m_classesByUUID.end())
  {
    return nullptr;
  }

  const auto instance = classes->second.find(className);
  return instance == classes->second.end() ? nullptr : &instance->second;
}

bool AttachedScripts::hasAnyAttached(const uuids::uuid& uuid) const
{
  return m_classesByUUID.contains(uuid);
}

bool AttachedScripts::empty() const
{
  return m_classesByUUID.empty();
}
