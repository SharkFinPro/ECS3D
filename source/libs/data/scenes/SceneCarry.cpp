#include "SceneCarry.h"
#include "../objects/Object.h"
#include "../objects/ObjectManager.h"
#include "../objects/components/Animator.h"
#include <algorithm>
#include <iterator>

namespace {
  // A marked object's children are still walked: the deletion pass moves the unmarked ones up.
  void collectSubtree(const ObjectManager& objects, const std::shared_ptr<Object>& object,
                      std::unordered_set<uuids::uuid>& out)
  {
    if (!objects.isMarkedForDeletion(object))
    {
      out.insert(object->getUUID());
    }

    for (const auto& child : object->getChildren())
    {
      collectSubtree(objects, child, out);
    }
  }

  // The named objects that can travel by themselves.
  [[nodiscard]] std::vector<std::shared_ptr<Object>> carriedRoots(const ObjectManager& from,
                                                                  const std::vector<uuids::uuid>& uuids)
  {
    std::vector<std::shared_ptr<Object>> listed;

    for (const auto& uuid : uuids)
    {
      const auto object = from.getObjectByUUID(uuid);

      if (object && std::ranges::find(listed, object) == listed.end())
      {
        listed.push_back(object);
      }
    }

    std::vector<std::shared_ptr<Object>> roots;

    std::ranges::copy_if(listed, std::back_inserter(roots), [&listed](const std::shared_ptr<Object>& object)
    {
      return std::ranges::none_of(listed, [&object](const std::shared_ptr<Object>& other)
      {
        return other->isAncestorOf(object);
      });
    });

    return roots;
  }

  void removeHeld(ObjectManager& to, const Object& carried)
  {
    if (const auto held = to.getObjectByUUID(carried.getUUID()))
    {
      to.removeSubtree(held);
    }

    for (const auto& child : carried.getChildren())
    {
      removeHeld(to, *child);
    }
  }

  // The snapshot that follows a scene change carries the states whose recorded edits it dropped.
  void markAnimatorsSent(const Object& object)
  {
    if (const auto animator = object.getComponent<Animator>(ComponentType::animator))
    {
      animator->markStateSent();
    }

    for (const auto& child : object.getChildren())
    {
      markAnimatorsSent(*child);
    }
  }
}

std::unordered_set<uuids::uuid> subtreeUUIDs(const ObjectManager& objects, const std::vector<uuids::uuid>& roots)
{
  std::unordered_set<uuids::uuid> uuids;

  for (const auto& root : roots)
  {
    const auto object = objects.getObjectByUUID(root);

    if (object && !objects.isMarkedForDeletion(object))
    {
      collectSubtree(objects, object, uuids);
    }
  }

  return uuids;
}

std::vector<std::shared_ptr<Object>> takeCarriedObjects(ObjectManager& from, const std::vector<uuids::uuid>& uuids)
{
  from.flushPendingAdditions();
  from.deleteObjectsMarkedForDeletion();

  // All chosen before any is detached, which would change who is below whom.
  auto roots = carriedRoots(from, uuids);

  for (const auto& object : roots)
  {
    if (object->getParent())
    {
      from.moveObject(object, nullptr, true);
    }

    from.removeSubtree(object);
  }

  return roots;
}

void placeCarriedObjects(ObjectManager& to, const std::vector<std::shared_ptr<Object>>& carried)
{
  // Every one before any is added, so a removal cannot take a carried object with it.
  for (const auto& object : carried)
  {
    removeHeld(to, *object);
  }

  for (const auto& object : carried)
  {
    to.adoptSubtree(object);
    markAnimatorsSent(*object);
  }
}
