#include "TriangleTree.h"
#include "TriangleEdges.h"
#include <algorithm>

namespace {
  constexpr uint32_t leafSize = 4;

  [[nodiscard]] TriangleBox boxOf(const std::span<const TriangleBox> boxes, const std::span<const uint32_t> triangles)
  {
    TriangleBox box;
    for (const uint32_t triangle : triangles)
    {
      box.add(boxes[triangle].min);
      box.add(boxes[triangle].max);
    }

    return box;
  }

  // The axis along which the triangles' box centers spread the furthest.
  [[nodiscard]] int widestAxis(const std::span<const TriangleBox> boxes, const std::span<const uint32_t> triangles)
  {
    TriangleBox centers;
    for (const uint32_t triangle : triangles)
    {
      centers.add(boxes[triangle].min * 0.5f + boxes[triangle].max * 0.5f);
    }

    const glm::vec3 extent = centers.max - centers.min;
    if (extent.x >= extent.y && extent.x >= extent.z)
    {
      return 0;
    }

    return extent.y >= extent.z ? 1 : 2;
  }
}

TriangleTree::TriangleTree(const std::span<const glm::vec3> positions, const std::span<const uint32_t> indices)
{
  std::vector<TriangleBox> boxes(indices.size() / 3);

  for (uint32_t t = 0; t < boxes.size(); ++t)
  {
    const glm::vec3& a = positions[indices[3 * t]];
    const glm::vec3& b = positions[indices[3 * t + 1]];
    const glm::vec3& c = positions[indices[3 * t + 2]];
    if (!hasArea(a, b, c))
    {
      continue;
    }

    boxes[t].add(a);
    boxes[t].add(b);
    boxes[t].add(c);
    m_leafTriangles.push_back(t);
  }

  build(boxes);
}

TriangleTree::TriangleTree(const std::span<const TriangleBox> boxes)
{
  for (uint32_t i = 0; i < boxes.size(); ++i)
  {
    if (boxes[i].min.x <= boxes[i].max.x)
    {
      m_leafTriangles.push_back(i);
    }
  }

  build(boxes);
}

void TriangleTree::build(const std::span<const TriangleBox> boxes)
{
  if (m_leafTriangles.empty())
  {
    return;
  }

  m_nodes.push_back({ {}, 0, static_cast<uint32_t>(m_leafTriangles.size()) });
  split(0, boxes);

  m_leafBoxes.reserve(m_leafTriangles.size());
  for (const uint32_t triangle : m_leafTriangles)
  {
    m_leafBoxes.push_back(boxes[triangle]);
  }
}

// Splits at the median, ties broken by index, so every platform gets the same tree.
void TriangleTree::split(const uint32_t node, const std::span<const TriangleBox> boxes)
{
  const uint32_t first = m_nodes[node].first;
  const uint32_t count = m_nodes[node].count;
  const std::span triangles(m_leafTriangles.data() + first, count);

  m_nodes[node].box = boxOf(boxes, triangles);
  if (count <= leafSize)
  {
    // nth_element leaves a half's order to the standard library.
    std::ranges::sort(triangles);
    return;
  }

  const int axis = widestAxis(boxes, triangles);
  const uint32_t half = count / 2;

  std::nth_element(triangles.begin(), triangles.begin() + half, triangles.end(),
                   [boxes, axis](const uint32_t a, const uint32_t b)
  {
    const float left = boxes[a].min[axis] * 0.5f + boxes[a].max[axis] * 0.5f;
    const float right = boxes[b].min[axis] * 0.5f + boxes[b].max[axis] * 0.5f;

    return left < right || (!(right < left) && a < b);
  });

  const auto children = static_cast<uint32_t>(m_nodes.size());
  m_nodes.push_back({ {}, first, half });
  m_nodes.push_back({ {}, first + half, count - half });
  m_nodes[node].first = children;
  m_nodes[node].count = 0;

  split(children, boxes);
  split(children + 1, boxes);
}
