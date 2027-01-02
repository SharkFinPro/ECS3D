#include "DuplicateReferences.h"
#include "Object.h"
#include "components/FixedJoint.h"
#include "components/HingeJoint.h"
#include "components/Script.h"
#include "../ScriptObjectReferences.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>

void DuplicateReferences::add(const Object& source, const std::shared_ptr<Object>& copy)
{
  mapTree(source, copy);
}

void DuplicateReferences::retarget() const
{
  for (const auto& copy : m_copied)
  {
    retargetObject(*copy);
  }
}

void DuplicateReferences::mapTree(const Object& source, const std::shared_ptr<Object>& copy)
{
  // A source that is itself a copy from this batch has references that are already right.
  if (!m_made.contains(source.getUUID()) && m_copies.emplace(source.getUUID(), copy->getUUID()).second)
  {
    m_copiesByText.emplace(uuids::to_string(source.getUUID()), uuids::to_string(copy->getUUID()));
  }
  m_made.insert(copy->getUUID());
  m_copied.push_back(copy);

  const auto& sourceChildren = source.getChildren();
  const auto& copyChildren = copy->getChildren();
  for (std::size_t i = 0; i < std::min(sourceChildren.size(), copyChildren.size()); ++i)
  {
    mapTree(*sourceChildren[i], copyChildren[i]);
  }
}

void DuplicateReferences::retargetObject(const Object& object) const
{
  if (const auto joint = object.getComponent<HingeJoint>(ComponentType::hingeJoint))
  {
    joint->retargetConnectedObject(m_copies);
  }

  if (const auto joint = object.getComponent<FixedJoint>(ComponentType::fixedJoint))
  {
    joint->retargetConnectedObject(m_copies);
  }

  for (const auto& component : object.getScripts())
  {
    const auto script = std::dynamic_pointer_cast<Script>(component);
    if (!script || !script->getFields().is_array())
    {
      continue;
    }

    auto fields = script->getFields();
    for (auto& entry : fields)
    {
      retargetScriptObjectReference(entry, m_copiesByText);
    }
    script->setFields(fields);
  }
}
