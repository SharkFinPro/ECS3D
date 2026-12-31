#ifndef TRIANGLETREE_H
#define TRIANGLETREE_H

#include <glm/common.hpp>
#include <glm/vec3.hpp>
#include <glm/vector_relational.hpp>
#include <array>
#include <cstdint>
#include <limits>
#include <span>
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

private:
  std::vector<Node> m_nodes;
  std::vector<uint32_t> m_leafTriangles;
  std::vector<TriangleBox> m_leafBoxes;

  void build(std::span<const TriangleBox> boxes);
  void split(uint32_t node, std::span<const TriangleBox> boxes);
};

#endif //TRIANGLETREE_H
