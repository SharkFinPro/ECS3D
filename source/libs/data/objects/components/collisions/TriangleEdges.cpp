#include "TriangleEdges.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <optional>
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

  // An edge of one triangle: its start, its run, and the unit directions up and off the triangle.
  struct Rim {
    glm::dvec3 from;
    glm::dvec3 along;
    glm::dvec3 normal;
    glm::dvec3 outward;
    double length;
  };

  using Span = std::pair<double, double>;

  // The part of the rim, as fractions of it, that lies over the triangle when nudged off the rim's own side.
  [[nodiscard]] std::optional<Span> coveredBy(const Rim& rim, const std::array<glm::dvec3, 3>& corners)
  {
    const glm::dvec3 normal = glm::normalize(normalOf(corners[0], corners[1], corners[2]));
    // Far from the origin, floats are coarser than the edge is precise.
    const glm::dvec3 far = glm::abs(rim.from) + glm::abs(rim.along);
    const double tolerance = std::max(rim.length * 1.0e-4, std::max({ far.x, far.y, far.z }) * 2.4e-7);
    const glm::dvec3 from = rim.from + rim.outward * (tolerance * 2.0);
    if (glm::dot(normal, rim.normal) < 1.0 - std::max(1.0e-6, std::pow(2.0 * tolerance / rim.length, 2.0)) ||
        std::abs(glm::dot(normal, rim.from - corners[0])) > tolerance ||
        std::abs(glm::dot(normal, rim.from + rim.along - corners[0])) > tolerance)
    {
      return std::nullopt;
    }

    Span span{ 0.0, 1.0 };
    for (std::size_t side = 0; side < 3; ++side)
    {
      const glm::dvec3 out = glm::normalize(glm::cross(corners[(side + 1) % 3] - corners[side], normal));
      const double start = glm::dot(out, from - corners[side]) - tolerance;
      const double rate = glm::dot(out, rim.along);
      if (std::abs(rate) <= 1.0e-12 * rim.length)
      {
        span.second = start > 0.0 ? -1.0 : span.second;
      }
      else if (rate > 0.0)
      {
        span.second = std::min(span.second, -start / rate);
      }
      else
      {
        span.first = std::max(span.first, -start / rate);
      }
    }

    return span.first < span.second ? std::optional(span) : std::nullopt;
  }

  // Two join the triangle to what carries on from it. All of them, on a mesh piled on itself, run to millions.
  void record(std::vector<std::pair<uint32_t, uint32_t>>* covering, std::vector<std::pair<uint32_t, uint32_t>>& coverers)
  {
    if (covering)
    {
      coverers.resize(std::min<std::size_t>(coverers.size(), 2));
      covering->insert(covering->end(), coverers.begin(), coverers.end());
    }
  }

  [[nodiscard]] bool isWhole(std::vector<Span>& spans)
  {
    constexpr double slack = 1.0e-3;
    std::ranges::sort(spans);
    double reached = 0.0;
    for (const auto& [first, second] : spans)
    {
      if (first > reached + slack)
      {
        return false;
      }
      reached = std::max(reached, second);
    }

    return reached >= 1.0 - slack;
  }

  [[nodiscard]] std::array<glm::dvec3, 3> cornersOf(const std::span<const glm::vec3> positions,
                                                    const std::span<const uint32_t> indices, const std::size_t triangle)
  {
    return { glm::dvec3(positions[indices[3 * triangle]]), glm::dvec3(positions[indices[3 * triangle + 1]]),
             glm::dvec3(positions[indices[3 * triangle + 2]]) };
  }

  [[nodiscard]] Rim rimOf(const std::array<glm::dvec3, 3>& corners, const std::size_t side)
  {
    const glm::dvec3 from = corners[side];
    const glm::dvec3 along = corners[(side + 1) % 3] - from;
    const glm::dvec3 normal = glm::normalize(normalOf(corners[0], corners[1], corners[2]));

    return { from, along, normal, glm::normalize(glm::cross(along, normal)), glm::length(along) };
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

std::vector<uint32_t> weldPositions(const std::span<const glm::vec3> positions)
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

bool hasArea(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
{
  const glm::dvec3 ab = glm::dvec3(b) - glm::dvec3(a);
  const glm::dvec3 ac = glm::dvec3(c) - glm::dvec3(a);
  const glm::dvec3 normal = glm::cross(ab, ac);
  const double longest = std::max({ glm::dot(ab, ab), glm::dot(ac, ac), glm::dot(ac - ab, ac - ab) });

  // The height over the longest edge is at least a millionth of it.
  return glm::dot(normal, normal) > 1.0e-12 * longest * longest;
}

void coverOuterEdges(const std::span<const glm::vec3> positions, const std::span<const uint32_t> indices,
                     const TriangleTree& tree, std::vector<uint8_t>& flags,
                     std::vector<std::pair<uint32_t, uint32_t>>* covering)
{
  std::size_t budget = 8'000'000;
  std::vector<Span> spans;
  std::vector<std::pair<uint32_t, uint32_t>> coverers;

  for (std::size_t edge = 0; edge < flags.size() * 3 && budget > 0; ++edge)
  {
    const std::size_t triangle = edge / 3;
    const auto side = static_cast<uint32_t>(edge % 3);
    const auto corners = cornersOf(positions, indices, triangle);
    if ((flags[triangle] & outerEdgeBit(side)) == 0 || !hasArea(corners[0], corners[1], corners[2]))
    {
      continue;
    }

    const Rim rim = rimOf(corners, side);
    const glm::dvec3 far = glm::abs(rim.from) + glm::abs(rim.along);
    const auto around = static_cast<float>(std::max(rim.length * 1.0e-3, std::max({ far.x, far.y, far.z }) * 5.0e-7));
    TriangleBox box;
    for (const glm::dvec3& end : { rim.from, rim.from + rim.along })
    {
      box.add(glm::vec3(end) - around);
      box.add(glm::vec3(end) + around);
    }

    spans.clear();
    coverers.clear();
    tree.forEachOverlapping(box, [&](const uint32_t other)
    {
      budget -= budget > 0 ? 1 : 0;
      if (const auto span = other == triangle ? std::nullopt : coveredBy(rim, cornersOf(positions, indices, other)))
      {
        spans.push_back(*span);
        coverers.emplace_back(static_cast<uint32_t>(triangle), other);
      }
    });

    if (isWhole(spans))
    {
      flags[triangle] &= static_cast<uint8_t>(~outerEdgeBit(side));
      record(covering, coverers);
    }
  }
}

std::vector<uint8_t> triangleEdgeFlags(const std::span<const glm::vec3> positions,
                                       const std::span<const uint32_t> indices, std::vector<uint32_t>* opposite)
{
  constexpr uint8_t allOuter = 0x07;

  const std::vector<uint32_t> welded = weldPositions(positions);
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
