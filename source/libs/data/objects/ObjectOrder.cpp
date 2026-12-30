#include "ObjectOrder.h"
#include <algorithm>

std::vector<Object*> objectsInListOrder(const ObjectManager& manager, const ComponentType type)
{
  auto objects = manager.getObjectsWith(type);

  // The list keeps joining order until a removal or a late component disturbs it.
  if (!std::ranges::is_sorted(objects, {}, &Object::getListOrder))
  {
    std::ranges::sort(objects, {}, &Object::getListOrder);
  }

  return objects;
}

std::vector<std::size_t> treePathOf(const ObjectManager& manager, const Object& object)
{
  std::vector<std::size_t> path;
  std::shared_ptr<Object> parent;

  for (const Object* current = &object; current; current = parent.get())
  {
    parent = current->getParent();
    const auto& siblings = parent ? parent->getChildren() : manager.getObjects();

    const auto found = std::ranges::find_if(siblings, [current](const auto& sibling)
    {
      return sibling.get() == current;
    });
    if (found == siblings.end())
    {
      return {};
    }

    path.push_back(static_cast<std::size_t>(found - siblings.begin()));
  }

  std::ranges::reverse(path);

  return path;
}
