#ifndef OBJECTORDER_H
#define OBJECTORDER_H

#include "Object.h"
#include "ObjectManager.h"
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

// getObjectsWith(type), sorted into getAllObjects() order.
[[nodiscard]] std::vector<Object*> objectsInListOrder(const ObjectManager& manager, ComponentType type);

// object's sibling positions from the root list down. Empty when a walk of manager's tree does not reach it.
[[nodiscard]] std::vector<std::size_t> treePathOf(const ObjectManager& manager, const Object& object);

// The first match of a depth-first walk of the tree, among the objects that own a component under type. The walk
// reaches pending additions under listed parents, so those are candidates too.
template<typename Match>
[[nodiscard]] std::shared_ptr<Object> firstInTreeOrder(const ObjectManager& manager, const ComponentType type,
                                                       Match&& match)
{
  Object* first = nullptr;
  std::vector<std::size_t> firstPath;

  const auto consider = [&](Object& object)
  {
    if (!match(std::as_const(object)))
    {
      return;
    }

    auto path = treePathOf(manager, object);
    if (!path.empty() && (!first || path < firstPath))
    {
      first = &object;
      firstPath = std::move(path);
    }
  };

  for (auto* object : manager.getObjectsWith(type))
  {
    consider(*object);
  }

  for (const auto& object : manager.getPendingAdditions())
  {
    consider(*object);
  }

  return first ? first->shared_from_this() : nullptr;
}

#endif //OBJECTORDER_H
