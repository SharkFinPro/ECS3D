#include "TriangleEdges.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace {
  constexpr double levelSlope = 1.0e-6;

  struct Edge {
    uint64_t ends = 0;     // the two welded vertex ids, the lower one high
    uint32_t triangle = 0;
    uint8_t side = 0;
    bool ascending = false;
  };

  [[nodiscard]] glm::dvec3 normalOf(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c)
  {
    return glm::cross(b - a, c - a);
  }

  struct PositionHash {
    std::size_t operator()(const std::array<uint32_t, 3>& key) const
    {
      return weldHash(key);
    }
  };

  // For each vertex, the id of the first one at the same position.
  [[nodiscard]] std::vector<uint32_t> weld(const std::span<const glm::vec3> positions)
  {
    std::unordered_map<std::array<uint32_t, 3>, uint32_t, PositionHash> first;
    first.reserve(positions.size());
    std::vector<uint32_t> ids(positions.size());

    for (uint32_t i = 0; i < positions.size(); ++i)
    {
      // Adding zero makes -0 and +0 one position.
      const glm::vec3 p = positions[i] + glm::vec3(0.0f);
      const std::array key{ std::bit_cast<uint32_t>(p.x), std::bit_cast<uint32_t>(p.y),
                            std::bit_cast<uint32_t>(p.z) };
      ids[i] = first.try_emplace(key, i).first->second;
    }

    return ids;
  }

  [[nodiscard]] std::vector<Edge> sortedEdges(const std::span<const glm::vec3> positions,
                                              const std::span<const uint32_t> indices,
                                              const std::vector<uint32_t>& welded)
  {
    std::vector<Edge> edges;
    edges.reserve(indices.size());

    for (uint32_t t = 0; t < indices.size() / 3; ++t)
    {
      if (!hasArea(positions[indices[3 * t]], positions[indices[3 * t + 1]], positions[indices[3 * t + 2]]))
      {
        continue;
      }

      for (uint32_t side = 0; side < 3; ++side)
      {
        const uint32_t from = welded[indices[3 * t + side]];
        const uint32_t to = welded[indices[3 * t + (side + 1) % 3]];
        const uint64_t ends = static_cast<uint64_t>(std::min(from, to)) << 32 | std::max(from, to);
        edges.push_back({ ends, t, static_cast<uint8_t>(side), from < to });
      }
    }

    // Which of a shared edge's triangles comes first decides which the fold is measured from.
    std::ranges::sort(edges, {}, [](const Edge& edge) { return std::tuple(edge.ends, edge.triangle, edge.side); });

    return edges;
  }

  enum class Seam { outer, convex, inner };

  [[nodiscard]] Seam seamOf(const std::span<const glm::vec3> positions, const std::span<const uint32_t> indices,
                            const Edge& first, const Edge& second)
  {
    if (first.ascending == second.ascending)
    {
      return Seam::outer;
    }

    const auto corner = [&positions, &indices](const Edge& edge, const uint32_t offset)
    {
      return glm::dvec3(positions[indices[3 * edge.triangle + (edge.side + offset) % 3]]);
    };

    const glm::dvec3 normal = glm::normalize(normalOf(corner(first, 0), corner(first, 1), corner(first, 2)));
    const glm::dvec3 other = glm::normalize(normalOf(corner(second, 0), corner(second, 1), corner(second, 2)));

    // Where the neighbor's far corner is against this face: below makes a ridge.
    const glm::dvec3 across = corner(second, 2) - corner(first, 0);
    const double height = glm::dot(normal, across);
    const double level = levelSlope * glm::length(across);
    if (height < -level)
    {
      return Seam::convex;
    }

    // Level and facing the other way is a sheet folded flat back.
    return height <= level && glm::dot(normal, other) < 0.0 ? Seam::outer : Seam::inner;
  }

  void markShared(const std::span<const glm::vec3> positions, const std::span<const uint32_t> indices,
                  const Edge& first, const Edge& second, std::vector<uint8_t>& flags, std::vector<uint32_t>* opposite)
  {
    const Seam seam = seamOf(positions, indices, first, second);
    if (seam == Seam::outer)
    {
      return;
    }

    for (const auto& [edge, neighbor] : { std::pair{ &first, &second }, std::pair{ &second, &first } })
    {
      flags[edge->triangle] &= static_cast<uint8_t>(~outerEdgeBit(edge->side));
      if (seam == Seam::convex)
      {
        flags[edge->triangle] |= convexEdgeBit(edge->side);
      }
      if (opposite)
      {
        (*opposite)[3 * edge->triangle + edge->side] = indices[3 * neighbor->triangle + (neighbor->side + 2) % 3];
      }
    }
  }
}

std::size_t weldHash(const std::array<uint32_t, 3>& bits)
{
  // The splitmix64 finalizer over x and y, then z.
  const auto mix = [](uint64_t value)
  {
    value = (value ^ value >> 30) * 0xBF58476D1CE4E5B9ull;
    value = (value ^ value >> 27) * 0x94D049BB133111EBull;

    return value ^ value >> 31;
  };

  return static_cast<std::size_t>(mix(mix(static_cast<uint64_t>(bits[0]) << 32 | bits[1]) ^ bits[2]));
}

bool hasArea(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
{
  const glm::dvec3 ab = glm::dvec3(b) - glm::dvec3(a);
  const glm::dvec3 ac = glm::dvec3(c) - glm::dvec3(a);
  const glm::dvec3 normal = glm::cross(ab, ac);
  const double longest = std::max({ glm::dot(ab, ab), glm::dot(ac, ac), glm::dot(ac - ab, ac - ab) });

  // The height over the longest edge is at least a millionth of it.
  return glm::dot(normal, normal) > 1.0e-12 * longest * longest;
}

std::vector<uint8_t> triangleEdgeFlags(const std::span<const glm::vec3> positions,
                                       const std::span<const uint32_t> indices, std::vector<uint32_t>* opposite)
{
  constexpr uint8_t allOuter = 0x07;

  const std::vector<uint32_t> welded = weld(positions);
  const std::vector<Edge> edges = sortedEdges(positions, indices, welded);

  std::vector<uint8_t> flags(indices.size() / 3, allOuter);
  if (opposite)
  {
    opposite->assign(indices.size(), noOppositeVertex);
  }

  for (std::size_t begin = 0, end = 0; begin < edges.size(); begin = end)
  {
    while (end < edges.size() && edges[end].ends == edges[begin].ends)
    {
      ++end;
    }

    if (end - begin == 2)
    {
      markShared(positions, indices, edges[begin], edges[begin + 1], flags, opposite);
    }
  }

  return flags;
}
