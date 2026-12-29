#include "Reparent.h"
#include "Object.h"
#include <algorithm>
#include <utility>

std::size_t ancestorDepth(const std::shared_ptr<Object>& object)
{
  std::size_t depth = 0;
  for (auto current = object->getParent(); current; current = current->getParent())
  {
    ++depth;
  }

  return depth;
}

// An explicit stack: this is asked about trees whose depth is what is being bounded.
std::size_t subtreeHeight(const std::shared_ptr<Object>& object)
{
  std::size_t height = 0;

  std::vector<std::pair<std::shared_ptr<Object>, std::size_t>> pending;
  pending.emplace_back(object, 0);

  while (!pending.empty())
  {
    const auto [current, currentHeight] = pending.back();
    pending.pop_back();

    height = std::max(height, currentHeight);

    for (const auto& child : current->getChildren())
    {
      pending.emplace_back(child, currentHeight + 1);
    }
  }

  return height;
}

bool canMoveUnder(const std::shared_ptr<Object>& object, const std::shared_ptr<Object>& parent)
{
  if (!parent)
  {
    return subtreeHeight(object) <= maxObjectDepth;
  }

  if (object == parent || object->isAncestorOf(parent))
  {
    return false;
  }

  return ancestorDepth(parent) + 1 + subtreeHeight(object) <= maxObjectDepth;
}
