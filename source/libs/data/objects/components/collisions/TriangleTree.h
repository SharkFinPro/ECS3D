#ifndef TRIANGLETREE_H
#define TRIANGLETREE_H

#include <glm/common.hpp>
#include <glm/vec3.hpp>
#include <glm/vector_relational.hpp>
#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

struct TriangleBox {
  glm::vec3 min{ std::numeric_limits<float>::max() };
  glm::vec3 max{ std::numeric_limits<float>::lowest() };

  void add(const glm::vec3& point)
  {
    min = glm::min(min, point);
    max = glm::max(max, point);
  }

  [[nodiscard]] bool overlaps(const TriangleBox& other) const
  {
    return glm::all(glm::lessThanEqual(min, other.max)) && glm::all(glm::greaterThanEqual(max, other.min));
  }

  // Where the ray from origin along direction enters this box widened by pad, in lengths of direction and not
  // below 0; infinity when it misses.
  [[nodiscard]] float entry(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& pad) const
  {
    float enter = 0.0f;
    float exit = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis)
    {
      const float low = min[axis] - pad[axis] - origin[axis];
      const float high = max[axis] + pad[axis] - origin[axis];
      if (direction[axis] == 0.0f)
      {
        if (low > 0.0f || high < 0.0f)
        {
          return std::numeric_limits<float>::infinity();
        }
        continue;
      }

      const float inverse = 1.0f / direction[axis];
      enter = glm::max(enter, glm::min(low * inverse, high * inverse));
      exit = glm::min(exit, glm::max(low * inverse, high * inverse));
    }

    return enter <= exit ? enter : std::numeric_limits<float>::infinity();
  }
};

// A bounding volume hierarchy over the triangles that have area, immutable once built.
class TriangleTree {
public:
  // A leaf holds count triangles from first in the leaf order; an inner node (count 0) has its two children at
  // first and first + 1.
  struct Node {
    TriangleBox box;
    uint32_t first = 0;
    uint32_t count = 0;
  };

  TriangleTree(std::span<const glm::vec3> positions, std::span<const uint32_t> indices);

  // Over any items by their boxes. One that was never added to is left out.
  explicit TriangleTree(std::span<const TriangleBox> boxes);

  // True when no triangle has area.
  [[nodiscard]] bool empty() const { return m_nodes.empty(); }

  // The box around every triangle in the tree. Only meaningful when not empty.
  [[nodiscard]] TriangleBox bounds() const { return m_nodes.empty() ? TriangleBox{} : m_nodes.front().box; }

  // Calls visit(triangle index) for each triangle whose own box overlaps query, in an order that depends on the tree.
  template <typename Visit>
  void forEachOverlapping(const TriangleBox& query, const Visit& visit) const
  {
    forEachWhere([&query](const TriangleBox& box) { return box.overlaps(query); }, visit);
  }

  // Calls visit(index) for each item whose own box is wanted. wanted must hold for every box around one it holds for.
  template <typename Wanted, typename Visit>
  void forEachWhere(const Wanted& wanted, const Visit& visit) const
  {
    // Median splits keep the depth near log2 of the triangle count, so the stack cannot fill.
    std::array<uint32_t, 64> stack{};
    std::size_t size = m_nodes.empty() ? 0 : 1;

    while (size > 0)
    {
      const Node& node = m_nodes[stack[--size]];
      if (!wanted(node.box))
      {
        continue;
      }

      if (node.count == 0)
      {
        stack[size++] = node.first;
        stack[size++] = node.first + 1;
        continue;
      }

      for (uint32_t i = node.first; i < node.first + node.count; ++i)
      {
        if (wanted(m_leafBoxes[i]))
        {
          visit(m_leafTriangles[i]);
        }
      }
    }
  }

  // Whether found(triangle index) is true for any triangle whose own box overlaps query.
  template <typename Found>
  [[nodiscard]] bool anyOverlapping(const TriangleBox& query, const Found& found) const
  {
    std::array<uint32_t, 64> stack{};
    std::size_t size = m_nodes.empty() ? 0 : 1;

    while (size > 0)
    {
      const Node& node = m_nodes[stack[--size]];
      if (!node.box.overlaps(query))
      {
        continue;
      }

      if (node.count == 0)
      {
        stack[size++] = node.first;
        stack[size++] = node.first + 1;
        continue;
      }

      for (uint32_t i = node.first; i < node.first + node.count; ++i)
      {
        if (m_leafBoxes[i].overlaps(query) && found(m_leafTriangles[i]))
        {
          return true;
        }
      }
    }

    return false;
  }

  // Calls visit(triangle index) for the triangles of every leaf the ray enters within limit, nearer nodes first.
  // visit returns the limit from then on, so a hit cuts off what lies beyond it. pad widens every box.
  template <typename Visit>
  void forEachAlongRay(const glm::vec3& origin, const glm::vec3& direction, float limit,
                       const glm::vec3& pad, const Visit& visit) const
  {
    std::array<std::pair<uint32_t, float>, 64> stack{};
    std::size_t size = 0;
    const auto push = [&](const uint32_t node, const float entry)
    {
      if (entry <= limit && entry < std::numeric_limits<float>::infinity())
      {
        stack[size++] = { node, entry };
      }
    };

    if (!m_nodes.empty())
    {
      push(0, m_nodes.front().box.entry(origin, direction, pad));
    }

    while (size > 0)
    {
      const auto [index, entry] = stack[--size];
      const Node& node = m_nodes[index];
      if (entry > limit)
      {
        continue;
      }

      if (node.count == 0)
      {
        const float left = m_nodes[node.first].box.entry(origin, direction, pad);
        const float right = m_nodes[node.first + 1].box.entry(origin, direction, pad);
        const uint32_t nearer = left <= right ? 0 : 1;
        push(node.first + 1 - nearer, glm::max(left, right));
        push(node.first + nearer, glm::min(left, right));
        continue;
      }

      for (uint32_t i = node.first; i < node.first + node.count; ++i)
      {
        if (m_leafBoxes[i].entry(origin, direction, pad) <= limit)
        {
          limit = visit(m_leafTriangles[i]);
        }
      }
    }
  }

private:
  std::vector<Node> m_nodes;
  std::vector<uint32_t> m_leafTriangles;
  std::vector<TriangleBox> m_leafBoxes;

  void build(std::span<const TriangleBox> boxes);
  void split(uint32_t node, std::span<const TriangleBox> boxes);
};

#endif //TRIANGLETREE_H
