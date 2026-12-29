#include "WorldBindings.h"
#include "BindingContext.h"
#include <Log.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/Reparent.h>
#include <memory>
#include <string>
#include <utility>
#include <uuid.h>

namespace {
  // As in WorldBindings.cpp: the returned pointer is valid until the next call here on the same thread.
  thread_local std::string s_hierarchyBuffer;

  const char* keep(std::string value)
  {
    s_hierarchyBuffer = std::move(value);
    return s_hierarchyBuffer.c_str();
  }

  std::shared_ptr<Object> objectFor(const char* uuid)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));

    return parsed.has_value() ? objectManager->getObjectByUUID(parsed.value()) : nullptr;
  }

  std::shared_ptr<Object> descendantNamed(const Object& object, const std::string& name)
  {
    for (const auto& child : object.getChildren())
    {
      if (child->getName() == name)
      {
        return child;
      }
    }

    for (const auto& child : object.getChildren())
    {
      if (auto found = descendantNamed(*child, name))
      {
        return found;
      }
    }

    return nullptr;
  }

  bool refuseMove(const std::string& reason)
  {
    Log::warn(LogCategory::script, "World.setParent refused: " + reason);
    return false;
  }
}

const char* WorldBindingsProvider::bindGetParent(const char* uuid)
{
  const auto object = objectFor(uuid);
  const auto parent = object ? object->getParent() : nullptr;

  return keep(parent ? uuids::to_string(parent->getUUID()) : "");
}

const char* WorldBindingsProvider::bindGetChildren(const char* uuid)
{
  const auto object = objectFor(uuid);
  if (!object)
  {
    return keep("");
  }

  std::string result;
  for (const auto& child : object->getChildren())
  {
    if (!result.empty())
    {
      result += ',';
    }
    result += uuids::to_string(child->getUUID());
  }

  return keep(std::move(result));
}

const char* WorldBindingsProvider::bindFindChild(const char* uuid, const char* name)
{
  const auto object = objectFor(uuid);
  const auto found = object && name ? descendantNamed(*object, name) : nullptr;

  return keep(found ? uuids::to_string(found->getUUID()) : "");
}

bool WorldBindingsProvider::bindSetParent(const char* uuid, const char* parentUuid, const bool keepWorldTransform)
{
  const auto objectManager = BindingContext::getObjectManager();

  // A stopped scene's tree is the authored one, so a move there would be saved.
  if (!objectManager || !objectManager->isStarted())
  {
    return refuseMove("the scene is not running.");
  }

  const auto object = objectFor(uuid);
  const bool toRoot = !parentUuid || parentUuid[0] == '\0';
  const auto parent = toRoot ? nullptr : objectFor(parentUuid);

  if (!object || (!toRoot && !parent))
  {
    return refuseMove("unknown object or parent.");
  }

  if (objectManager->isMarkedForDeletion(object) || (parent && objectManager->isMarkedForDeletion(parent)))
  {
    return refuseMove("the object or parent is being destroyed.");
  }

  if (object->getParent() == parent)
  {
    return true;
  }

  if (!canMoveUnder(object, parent))
  {
    return refuseMove("'" + object->getName() + "' cannot go under itself, its own descendant or a tree that deep.");
  }

  BindingContext::sealSpawns();
  objectManager->moveObject(object, parent, keepWorldTransform);
  BindingContext::recordMove(*object, parent.get());

  return true;
}
