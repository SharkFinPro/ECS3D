#include "MeshCheck.h"
#include <glm/common.hpp>
#include <glm/ext/vector_int3_sized.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
  // Both are relative to the size of what they measure.
  constexpr float weldTolerance = 1e-5f;
  constexpr double volumeTolerance = 1e-6;

  // A part is open by mistake when boundary length^2 < this * area. A flat or unrolled sheet is at least 4 pi.
  constexpr double holeRatio = 8.0;

  // Only the largest outward parts are tried as the shell around a cavity, so many parts stay quick.
  constexpr std::size_t maxShells = 1024;

  using Triangle = std::array<uint32_t, 3>;

  struct Bounds {
    glm::vec3 min{ std::numeric_limits<float>::max() };
    glm::vec3 max{ std::numeric_limits<float>::lowest() };

    void add(const glm::vec3& point)
    {
      min = glm::min(min, point);
      max = glm::max(max, point);
    }

    [[nodiscard]] bool contains(const Bounds& other) const
    {
      return glm::all(glm::lessThanEqual(min, other.min)) && glm::all(glm::greaterThanEqual(max, other.max));
    }
  };

  struct DisjointSet {
    std::vector<uint32_t> parent;

    explicit DisjointSet(const std::size_t count)
      : parent(count)
    {
      std::iota(parent.begin(), parent.end(), 0u);
    }

    [[nodiscard]] uint32_t root(uint32_t item)
    {
      while (parent[item] != item)
      {
        parent[item] = parent[parent[item]];
        item = parent[item];
      }

      return item;
    }

    void join(const uint32_t a, const uint32_t b)
    {
      parent[root(a)] = root(b);
    }
  };

  struct Edge {
    int uses = 0;
    int direction = 0; // +1 for a use from the lower vertex to the higher, -1 for the other way
    uint32_t triangle = 0;
  };

  using Edges = std::unordered_map<uint64_t, Edge>;

  uint64_t edgeKey(const uint32_t a, const uint32_t b)
  {
    return static_cast<uint64_t>(std::min(a, b)) << 32 | std::max(a, b);
  }

  uint64_t cellKey(const glm::i64vec3& cell)
  {
    return static_cast<uint64_t>(cell.x) * 73856093u ^ static_cast<uint64_t>(cell.y) * 19349663u ^
      static_cast<uint64_t>(cell.z) * 83492791u;
  }

  bool allFinite(const std::span<const glm::vec3> positions)
  {
    return std::all_of(positions.begin(), positions.end(), [](const glm::vec3& p) {
      return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    });
  }

  // For each position, the index of the first one within the tolerance of it. Cells are counted from origin,
  // the mesh's low corner, so their numbers stay small.
  std::vector<uint32_t> weld(const std::span<const glm::vec3> positions, const glm::vec3 origin,
                             const float tolerance)
  {
    std::vector<uint32_t> welded(positions.size());
    std::unordered_multimap<uint64_t, uint32_t> cells;
    const float cellSize = tolerance * 2.0f;

    for (uint32_t i = 0; i < positions.size(); ++i)
    {
      welded[i] = i;
      const glm::vec3 local = positions[i] - origin;
      const auto low = glm::i64vec3(glm::floor((local - tolerance) / cellSize));

      for (int corner = 0; corner < 8 && welded[i] == i; ++corner)
      {
        const glm::i64vec3 step(corner & 1, corner >> 1 & 1, corner >> 2 & 1);
        const auto [first, last] = cells.equal_range(cellKey(low + step));
        const auto match = std::find_if(first, last, [&](const auto& entry) {
          return glm::distance(positions[entry.second], positions[i]) <= tolerance;
        });

        if (match != last)
        {
          welded[i] = match->second;
        }
      }

      if (welded[i] == i)
      {
        cells.emplace(cellKey(glm::i64vec3(glm::floor(local / cellSize))), i);
      }
    }

    return welded;
  }

  // The welded triangles, without the ones that collapse to a line or a point. A thin triangle with three
  // distinct corners stays: removing it would open the seam it stitches.
  std::vector<Triangle> weldedTriangles(const std::span<const glm::vec3> positions,
                                        const std::span<const uint32_t> indices)
  {
    if (!allFinite(positions))
    {
      return {};
    }

    Bounds bounds;
    for (const auto& position : positions)
    {
      bounds.add(position);
    }

    const float diagonal = glm::distance(bounds.min, bounds.max);
    // A huge mesh overflows the diagonal, and a tiny one has no tolerance left to weld with.
    const float tolerance = diagonal * weldTolerance;
    if (!std::isfinite(diagonal) || tolerance < std::numeric_limits<float>::min())
    {
      return {};
    }

    const auto welded = weld(positions, bounds.min, tolerance);
    std::vector<Triangle> triangles;

    for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
    {
      if (std::max({ indices[i], indices[i + 1], indices[i + 2] }) >= positions.size())
      {
        continue;
      }

      const Triangle t{ welded[indices[i]], welded[indices[i + 1]], welded[indices[i + 2]] };
      if (t[0] != t[1] && t[1] != t[2] && t[0] != t[2])
      {
        triangles.push_back(t);
      }
    }

    return triangles;
  }

  Edges collectEdges(const std::vector<Triangle>& triangles, DisjointSet& parts)
  {
    Edges edges;

    for (uint32_t i = 0; i < triangles.size(); ++i)
    {
      for (std::size_t side = 0; side < 3; ++side)
      {
        const uint32_t from = triangles[i][side];
        const uint32_t to = triangles[i][(side + 1) % 3];
        auto& edge = edges[edgeKey(from, to)];
        if (edge.uses == 0)
        {
          edge.triangle = i;
        }

        ++edge.uses;
        edge.direction += from < to ? 1 : -1;
        parts.join(i, edge.triangle);
      }
    }

    return edges;
  }

  struct Part {
    std::vector<uint32_t> triangles;
    std::vector<std::pair<uint32_t, uint32_t>> boundary;
    std::size_t edgeCount = 0;
    std::size_t reversedEdges = 0;
  };

  std::map<uint32_t, Part> splitParts(const std::vector<Triangle>& triangles)
  {
    DisjointSet joined(triangles.size());
    const Edges edges = collectEdges(triangles, joined);
    std::map<uint32_t, Part> parts;

    for (uint32_t i = 0; i < triangles.size(); ++i)
    {
      parts[joined.root(i)].triangles.push_back(i);
    }

    for (const auto& [key, edge] : edges)
    {
      auto& part = parts[joined.root(edge.triangle)];
      ++part.edgeCount;

      if (edge.uses == 1)
      {
        part.boundary.emplace_back(static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key));
      }
      else if (edge.uses == 2 && edge.direction != 0)
      {
        ++part.reversedEdges;
      }
    }

    return parts;
  }

  struct Loop {
    double length = 0.0;
    std::unordered_set<uint32_t> vertices;
    glm::vec3 center{ 0.0f };
    float radius = 0.0f;
  };

  std::vector<Loop> boundaryLoops(const std::span<const glm::vec3> positions, const Part& part)
  {
    // Sized by this part's boundary, not by the mesh, which may hold many thousands of parts.
    std::unordered_map<uint32_t, uint32_t> local;
    for (const auto& [a, b] : part.boundary)
    {
      local.try_emplace(a, static_cast<uint32_t>(local.size()));
      local.try_emplace(b, static_cast<uint32_t>(local.size()));
    }

    DisjointSet joined(local.size());
    for (const auto& [a, b] : part.boundary)
    {
      joined.join(local.at(a), local.at(b));
    }

    std::map<uint32_t, Loop> loops;
    for (const auto& [a, b] : part.boundary)
    {
      auto& loop = loops[joined.root(local.at(a))];
      loop.length += glm::distance(positions[a], positions[b]);
      loop.vertices.insert({ a, b });
    }

    std::vector<Loop> result;
    for (auto& [root, loop] : loops)
    {
      for (const uint32_t vertex : loop.vertices)
      {
        loop.center += positions[vertex] / static_cast<float>(loop.vertices.size());
      }

      for (const uint32_t vertex : loop.vertices)
      {
        loop.radius = std::max(loop.radius, glm::distance(positions[vertex], loop.center));
      }

      result.push_back(std::move(loop));
    }

    return result;
  }

  // A tube open at both ends: an annulus whose two openings are about as wide as the tube. Two small holes in
  // a ball have the same topology but are far narrower than it.
  bool isOpenTube(const std::span<const glm::vec3> positions, const std::vector<Triangle>& triangles,
                  const Part& part, const std::vector<Loop>& loops)
  {
    if (loops.size() != 2)
    {
      return false;
    }

    std::unordered_set<uint32_t> vertices;
    for (const uint32_t i : part.triangles)
    {
      vertices.insert(triangles[i].begin(), triangles[i].end());
    }

    if (vertices.size() + part.triangles.size() != part.edgeCount)
    {
      return false;
    }

    const glm::vec3 between = loops[1].center - loops[0].center;
    const float span = glm::length(between);
    const glm::vec3 axis = span > 0.0f ? between / span : glm::vec3(0.0f);

    float width = 0.0f;
    for (const uint32_t vertex : vertices)
    {
      width = std::max(width, glm::length(glm::cross(positions[vertex] - loops[0].center, axis)));
    }

    return std::min(loops[0].radius, loops[1].radius) >= width * 0.5f;
  }

  struct Solid {
    Bounds bounds;
    double area = 0.0;
    double volume = 0.0; // signed, meaningful for a closed part only
  };

  Solid measure(const std::span<const glm::vec3> positions, const std::vector<Triangle>& triangles,
                const Part& part)
  {
    Solid solid;
    // Volume is summed from a point on the part, which keeps precision far from the origin.
    const glm::dvec3 origin = positions[triangles[part.triangles.front()][0]];

    for (const uint32_t i : part.triangles)
    {
      std::array<glm::dvec3, 3> corners{};
      for (std::size_t c = 0; c < 3; ++c)
      {
        solid.bounds.add(positions[triangles[i][c]]);
        corners[c] = glm::dvec3(positions[triangles[i][c]]) - origin;
      }

      solid.area += glm::length(glm::cross(corners[1] - corners[0], corners[2] - corners[0])) / 2.0;
      solid.volume += glm::dot(corners[0], glm::cross(corners[1], corners[2])) / 6.0;
    }

    return solid;
  }

  bool hasHole(const std::span<const glm::vec3> positions, const std::vector<Triangle>& triangles,
               const Part& part, const double area)
  {
    double length = 0.0;
    for (const auto& [a, b] : part.boundary)
    {
      length += glm::distance(positions[a], positions[b]);
    }

    // Most open parts are sheets, which this settles without tracing their loops.
    if (length * length >= holeRatio * area)
    {
      return false;
    }

    return !isOpenTube(positions, triangles, part, boundaryLoops(positions, part));
  }

  // An inward part inside an outward one is the wall of a cavity, which is meant to face that way.
  std::size_t countInsideOut(const std::vector<Solid>& inward, std::vector<Bounds>& outward)
  {
    if (outward.size() > maxShells)
    {
      const auto larger = [](const Bounds& a, const Bounds& b) {
        return glm::distance(a.min, a.max) > glm::distance(b.min, b.max);
      };
      std::nth_element(outward.begin(), outward.begin() + maxShells, outward.end(), larger);
      outward.resize(maxShells);
    }

    return static_cast<std::size_t>(std::count_if(inward.begin(), inward.end(), [&](const Solid& solid) {
      return std::none_of(outward.begin(), outward.end(), [&](const Bounds& outer) {
        return outer.contains(solid.bounds);
      });
    }));
  }

  std::string counted(const std::size_t count, const char* one, const char* many)
  {
    return std::to_string(count) + " " + (count == 1 ? one : many);
  }
}

namespace meshCheck {
  Report check(const std::span<const glm::vec3> positions, const std::span<const uint32_t> indices)
  {
    Report report;
    if (indices.size() / 3 > maxTriangles)
    {
      return report;
    }

    const auto triangles = weldedTriangles(positions, indices);
    std::vector<Solid> inward;
    std::vector<Bounds> outward;

    for (const auto& [root, part] : splitParts(triangles))
    {
      const Solid solid = measure(positions, triangles, part);
      report.reversedEdges += part.reversedEdges;

      if (!part.boundary.empty())
      {
        if (hasHole(positions, triangles, part, solid.area))
        {
          report.openEdges += part.boundary.size();
        }
      }
      else if (part.reversedEdges == 0)
      {
        // A two-sided sheet is closed but encloses nothing.
        const double flat = volumeTolerance * solid.area * glm::distance(solid.bounds.min, solid.bounds.max);
        if (solid.volume < -flat)
        {
          inward.push_back(solid);
        }
        else if (solid.volume > flat)
        {
          outward.push_back(solid.bounds);
        }
      }
    }

    report.insideOutParts = countInsideOut(inward, outward);

    return report;
  }

  std::vector<std::string> warnings(const Report& report)
  {
    std::vector<std::string> result;

    if (report.openEdges > 0)
    {
      result.push_back(counted(report.openEdges, "open edge", "open edges") + ": some faces may be missing");
    }

    if (report.reversedEdges > 0)
    {
      result.push_back(counted(report.reversedEdges, "edge joins", "edges join") +
                       " faces that point opposite ways: some faces may be reversed");
    }

    if (report.insideOutParts > 0)
    {
      result.push_back(counted(report.insideOutParts, "part is", "parts are") + " inside out: faces point inward");
    }

    return result;
  }
}
