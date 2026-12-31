#include "BoundsTree.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace {
  // No leaf is left deeper than this many branches and one, which bounds the walk's stack.
  constexpr size_t deepest = 48;
  // An insert past it rebuilds a subtree taller than this many times log2 of its leaves.
  constexpr float tallPerDoubling = 4.0f;

  // The sphere and cylinder ray tests lose about a thousandth of the distance to cancellation.
  constexpr float padFloor = 1.0e-3f;
  constexpr float padPerDistance = 2.0e-3f;
  constexpr float padPerCoordinate = 1.0e-5f;
  constexpr float parallelDirection = 1.0e-12f;

  // Grows with the box, so the pad of a parent covers its children.
  [[nodiscard]] float padOf(const Bounds& bounds, const glm::vec3& from)
  {
    const glm::vec3 reach = max(abs(bounds.min - from), abs(bounds.max - from));
    const glm::vec3 size = max(max(abs(bounds.min), abs(bounds.max)), abs(from));

    return padFloor + padPerDistance * (reach.x + reach.y + reach.z)
      + padPerCoordinate * std::max({ size.x, size.y, size.z });
  }

  [[nodiscard]] Bounds unionOf(const Bounds& a, const Bounds& b)
  {
    return { min(a.min, b.min), max(a.max, b.max) };
  }

  [[nodiscard]] bool contains(const Bounds& outer, const Bounds& inner)
  {
    return unionOf(outer, inner).min == outer.min && unionOf(outer, inner).max == outer.max;
  }

  [[nodiscard]] float halfArea(const Bounds& bounds)
  {
    const glm::vec3 size = bounds.max - bounds.min;

    return size.x * size.y + size.y * size.z + size.z * size.x;
  }

  [[nodiscard]] float growth(const Bounds& node, const Bounds& added)
  {
    return halfArea(unionOf(node, added)) - halfArea(node);
  }

  struct RayTest {
    glm::vec3 origin;
    glm::vec3 dir;
    glm::vec3 inverse;
    float maxDistance;

    [[nodiscard]] std::optional<float> operator()(const Bounds& box, const float pad) const
    {
      float enter = 0.0f;
      float exit = maxDistance;

      for (int axis = 0; axis < 3; ++axis)
      {
        const float low = box.min[axis] - pad;
        const float high = box.max[axis] + pad;

        if (std::abs(dir[axis]) < parallelDirection)
        {
          if (origin[axis] < low || origin[axis] > high)
          {
            return std::nullopt;
          }
          continue;
        }

        const float first = (low - origin[axis]) * inverse[axis];
        const float second = (high - origin[axis]) * inverse[axis];
        enter = std::max(enter, std::min(first, second));
        exit = std::min(exit, std::max(first, second));
      }

      return enter <= exit ? std::optional(enter) : std::nullopt;
    }
  };

  // A moving box meets a box where its center's ray meets that box grown by its half extents.
  struct SweptTest {
    RayTest ray;
    glm::vec3 halfExtents;

    [[nodiscard]] std::optional<float> operator()(const Bounds& box, const float pad) const
    {
      return ray({ box.min - halfExtents, box.max + halfExtents }, pad);
    }
  };

  struct SphereTest {
    glm::vec3 center;
    float radius;

    [[nodiscard]] std::optional<float> operator()(const Bounds& box, const float pad) const
    {
      const glm::vec3 offset = center - clamp(center, box.min - pad, box.max + pad);

      return dot(offset, offset) <= radius * radius ? std::optional(0.0f) : std::nullopt;
    }
  };
}

void BoundsTree::build(const std::span<const std::pair<uint32_t, Bounds>> items)
{
  m_nodes.clear();
  m_freeNodes.clear();
  m_leafOf.clear();
  m_root = none;

  std::vector<uint32_t> leaves;
  leaves.reserve(items.size());
  for (const auto& [item, bounds] : items)
  {
    leaves.push_back(makeLeaf(item, bounds));
  }

  if (!leaves.empty())
  {
    m_root = split(leaves);
  }
}

uint32_t BoundsTree::split(const std::span<uint32_t> leaves)
{
  if (leaves.size() == 1)
  {
    return leaves.front();
  }

  const auto centerOf = [this](const uint32_t leaf)
  {
    return (m_nodes[leaf].bounds.min + m_nodes[leaf].bounds.max) * 0.5f;
  };

  Bounds centers;
  for (const uint32_t leaf : leaves)
  {
    centers.min = min(centers.min, centerOf(leaf));
    centers.max = max(centers.max, centerOf(leaf));
  }

  const glm::vec3 spread = centers.max - centers.min;
  const int axis = spread.x >= spread.y && spread.x >= spread.z ? 0 : (spread.y >= spread.z ? 1 : 2);
  const size_t half = leaves.size() / 2;
  std::ranges::nth_element(leaves, leaves.begin() + static_cast<std::ptrdiff_t>(half),
                           [&](const uint32_t a, const uint32_t b) { return centerOf(a)[axis] < centerOf(b)[axis]; });

  const uint32_t node = allocate();
  const std::array children{ split(leaves.first(half)), split(leaves.subspan(half)) };
  m_nodes[node].children = children;
  for (const uint32_t child : children)
  {
    m_nodes[child].parent = node;
  }

  m_nodes[node].bounds = unionOf(m_nodes[children[0]].bounds, m_nodes[children[1]].bounds);
  m_nodes[node].leaves = static_cast<uint32_t>(leaves.size());

  return node;
}

uint32_t BoundsTree::allocate()
{
  if (m_freeNodes.empty())
  {
    m_nodes.emplace_back();
    return static_cast<uint32_t>(m_nodes.size() - 1);
  }

  const uint32_t node = m_freeNodes.back();
  m_freeNodes.pop_back();
  m_nodes[node] = {};

  return node;
}

uint32_t BoundsTree::makeLeaf(const uint32_t item, const Bounds& bounds)
{
  if (item >= m_leafOf.size())
  {
    m_leafOf.resize(item + 1, none);
  }

  const uint32_t leaf = allocate();
  m_nodes[leaf].item = item;
  m_nodes[leaf].bounds = bounds;
  m_leafOf[item] = leaf;

  return leaf;
}

void BoundsTree::set(const uint32_t item, const Bounds& bounds)
{
  if (item >= m_leafOf.size() || m_leafOf[item] == none)
  {
    attach(makeLeaf(item, bounds));
    return;
  }

  const uint32_t leaf = m_leafOf[item];
  Node& node = m_nodes[leaf];
  if (node.bounds.min == bounds.min && node.bounds.max == bounds.max)
  {
    return;
  }

  // A small move stays under its parent, which keeps the tree as good as it was.
  if (node.parent != none && contains(m_nodes[node.parent].bounds, bounds))
  {
    node.bounds = bounds;
    refit(node.parent);
    return;
  }

  detach(leaf);
  m_nodes[leaf].bounds = bounds;
  attach(leaf);
}

void BoundsTree::erase(const uint32_t item)
{
  if (item >= m_leafOf.size() || m_leafOf[item] == none)
  {
    return;
  }

  detach(m_leafOf[item]);
  m_freeNodes.push_back(m_leafOf[item]);
  m_leafOf[item] = none;
}

void BoundsTree::attach(const uint32_t leaf)
{
  if (m_root == none)
  {
    m_root = leaf;
    m_nodes[leaf].parent = none;
    return;
  }

  const Bounds bounds = m_nodes[leaf].bounds;
  uint32_t sibling = m_root;
  size_t depth = 0;
  for (; m_nodes[sibling].item == none; ++depth)
  {
    const auto [left, right] = m_nodes[sibling].children;
    const float leftGrowth = growth(m_nodes[left].bounds, bounds);
    const float rightGrowth = growth(m_nodes[right].bounds, bounds);
    // Equal growth goes to the smaller side, so boxes on one spot still spread evenly.
    const bool goLeft = leftGrowth < rightGrowth
      || (!(rightGrowth < leftGrowth) && m_nodes[left].leaves <= m_nodes[right].leaves);
    sibling = goLeft ? left : right;
  }

  const uint32_t parent = allocate();
  const uint32_t above = m_nodes[sibling].parent;
  m_nodes[parent].parent = above;
  m_nodes[parent].children = { sibling, leaf };
  replaceChild(above, sibling, parent);
  m_nodes[sibling].parent = parent;
  m_nodes[leaf].parent = parent;
  refit(parent);

  if (depth >= deepest)
  {
    shorten(leaf);
  }
}

void BoundsTree::detach(const uint32_t leaf)
{
  const uint32_t parent = m_nodes[leaf].parent;
  if (parent == none)
  {
    m_root = none;
    return;
  }

  const auto& children = m_nodes[parent].children;
  const uint32_t sibling = children[0] == leaf ? children[1] : children[0];
  const uint32_t above = m_nodes[parent].parent;
  m_nodes[sibling].parent = above;
  replaceChild(above, parent, sibling);
  m_freeNodes.push_back(parent);
  refit(above);
}

void BoundsTree::replaceChild(const uint32_t parent, const uint32_t child, const uint32_t replacement)
{
  if (parent == none)
  {
    m_root = replacement;
    return;
  }

  auto& children = m_nodes[parent].children;
  children[children[0] == child ? 0 : 1] = replacement;
}

void BoundsTree::refit(uint32_t node)
{
  for (; node != none; node = m_nodes[node].parent)
  {
    const auto [left, right] = m_nodes[node].children;
    m_nodes[node].bounds = unionOf(m_nodes[left].bounds, m_nodes[right].bounds);
    m_nodes[node].leaves = m_nodes[left].leaves + m_nodes[right].leaves;
  }
}

// Finds the lowest node above the new leaf that is far taller than its leaf count needs, or else the root.
// Built again, its subtree is at least a level shorter, so every leaf in it is back within the limit.
void BoundsTree::shorten(const uint32_t leaf)
{
  uint32_t node = leaf;
  for (size_t branches = 0; m_nodes[node].parent != none; ++branches)
  {
    if (static_cast<float>(branches) > tallPerDoubling * std::log2(static_cast<float>(m_nodes[node].leaves)))
    {
      break;
    }
    node = m_nodes[node].parent;
  }

  rebuild(node);
}

void BoundsTree::rebuild(const uint32_t node)
{
  const uint32_t above = m_nodes[node].parent;
  std::vector<uint32_t> leaves;
  std::vector<uint32_t> pending{ node };

  while (!pending.empty())
  {
    const uint32_t next = pending.back();
    pending.pop_back();

    if (m_nodes[next].item != none)
    {
      leaves.push_back(next);
      continue;
    }

    pending.insert(pending.end(), m_nodes[next].children.begin(), m_nodes[next].children.end());
    m_freeNodes.push_back(next);
  }

  m_rebuiltLeaves += leaves.size();
  const uint32_t built = split(leaves);
  m_nodes[built].parent = above;
  replaceChild(above, node, built);
}

size_t BoundsTree::rebuiltLeaves() const
{
  return m_rebuiltLeaves;
}

template <typename Test>
void BoundsTree::walk(const Test& test, const glm::vec3& from, std::vector<Found>& out) const
{
  if (m_root == none)
  {
    return;
  }

  // The root's pad covers every node's, so it is computed once. Items are few enough to take their own.
  const float nodePad = padOf(m_nodes[m_root].bounds, from);

  // Holds at most one node per level and one more.
  std::array<uint32_t, deepest + 4> stack{ m_root };
  size_t depth = 1;

  while (depth > 0)
  {
    const Node& node = m_nodes[stack[--depth]];
    if (node.item != none)
    {
      if (const auto entry = test(node.bounds, padOf(node.bounds, from)))
      {
        out.push_back({ node.item, *entry });
      }
    }
    else if (test(node.bounds, nodePad))
    {
      stack[depth++] = node.children[0];
      stack[depth++] = node.children[1];
    }
  }
}

void BoundsTree::alongRay(const glm::vec3& origin, const glm::vec3& dir, const float maxDistance,
                          std::vector<Found>& out) const
{
  walk(RayTest{ origin, dir, 1.0f / dir, maxDistance }, origin, out);
}

void BoundsTree::alongBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::vec3& dir,
                          const float maxDistance, std::vector<Found>& out) const
{
  walk(SweptTest{ { center, dir, 1.0f / dir, maxDistance }, halfExtents }, center, out);
}

void BoundsTree::nearSphere(const glm::vec3& center, const float radius, std::vector<Found>& out) const
{
  walk(SphereTest{ center, std::abs(radius) }, center, out);
}
