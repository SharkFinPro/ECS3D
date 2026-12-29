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
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
  // Both are relative to the size of what they measure.
  constexpr float weldTolerance = 1e-5f;
  constexpr double volumeTolerance = 1e-6;

  // Against the part's area: an opening spanning more than sheetShare of it (its vector area) makes the part a
  // sheet or a dome. Otherwise the squared opening lengths, at least 4 pi for a flat or unrolled sheet, must
  // add up to less than holeRatio times it.
  constexpr double sheetShare = 0.36;
  constexpr double holeRatio = 12.0;

  // An opening enclosing no area for its length is a T-junction sliver, not a hole.
  constexpr double sliverRatio = 1e-6;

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
    uint32_t other = 0; // the second triangle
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
    cells.reserve(positions.size());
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

  Edges collectEdges(const std::vector<Triangle>& triangles)
  {
    Edges edges;
    edges.reserve(triangles.size() * 3);

    for (uint32_t i = 0; i < triangles.size(); ++i)
    {
      for (std::size_t side = 0; side < 3; ++side)
      {
        const uint32_t from = triangles[i][side];
        const uint32_t to = triangles[i][(side + 1) % 3];
        auto& edge = edges[edgeKey(from, to)];
        ++edge.uses;
        edge.direction += from < to ? 1 : -1;
        if (edge.uses == 1)
        {
          edge.triangle = i;
        }
        else
        {
          edge.other = i;
        }
      }
    }

    return edges;
  }

  struct Part {
    std::vector<uint32_t> triangles;
    std::vector<std::pair<uint32_t, uint32_t>> boundary; // each in its triangle's winding
    std::map<uint64_t, int> shared; // this part's uses of the edges used more than twice
    std::size_t edgeCount = 0;
    std::size_t reversedEdges = 0;

    // Enclosing a volume: no boundary, and every shared edge is passed in and out again.
    [[nodiscard]] bool closed() const
    {
      return boundary.empty() && reversedEdges == 0 &&
        std::all_of(shared.begin(), shared.end(), [](const auto& entry) { return entry.second == 2; });
    }
  };

  void countSharedEdges(const std::vector<Triangle>& triangles, const Edges& edges, DisjointSet& joined,
                        std::map<uint32_t, Part>& parts)
  {
    for (uint32_t i = 0; i < triangles.size(); ++i)
    {
      for (std::size_t side = 0; side < 3; ++side)
      {
        const uint64_t key = edgeKey(triangles[i][side], triangles[i][(side + 1) % 3]);
        if (edges.at(key).uses > 2)
        {
          ++parts[joined.root(i)].shared[key];
        }
      }
    }
  }

  // Parts are not joined across an edge used more than twice, so a fin or a touching solid stays on its own.
  std::map<uint32_t, Part> splitParts(const std::vector<Triangle>& triangles)
  {
    const Edges edges = collectEdges(triangles);
    DisjointSet joined(triangles.size());
    for (const auto& [key, edge] : edges)
    {
      if (edge.uses == 2)
      {
        joined.join(edge.triangle, edge.other);
      }
    }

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
        const auto low = static_cast<uint32_t>(key >> 32);
        const auto high = static_cast<uint32_t>(key);
        part.boundary.push_back(edge.direction > 0 ? std::pair(low, high) : std::pair(high, low));
      }
      else if (edge.uses == 2 && edge.direction != 0)
      {
        ++part.reversedEdges;
      }
    }

    countSharedEdges(triangles, edges, joined, parts);

    return parts;
  }

  struct Loop {
    std::vector<std::pair<uint32_t, uint32_t>> edges;
    double length = 0.0;
    double area = 0.0; // of the vector area, which is what the loop spans
  };

  using Successors = std::map<uint32_t, std::vector<uint32_t>>;

  Loop measureLoop(const std::span<const glm::vec3> positions, const std::span<const uint32_t> path)
  {
    Loop loop;
    const glm::dvec3 origin = positions[path.front()];
    glm::dvec3 area(0.0);

    for (std::size_t i = 0; i + 1 < path.size(); ++i)
    {
      const glm::dvec3 a = glm::dvec3(positions[path[i]]) - origin;
      const glm::dvec3 b = glm::dvec3(positions[path[i + 1]]) - origin;
      loop.edges.emplace_back(path[i], path[i + 1]);
      loop.length += glm::distance(a, b);
      area += glm::cross(a, b);
    }

    loop.area = glm::length(area) / 2.0;

    return loop;
  }

  // Follows boundary edges from start, cutting off a loop each time the walk meets itself. Holes that only
  // touch at a corner are then measured one by one.
  void traceLoops(const std::span<const glm::vec3> positions, const uint32_t start, Successors& next,
                  std::vector<Loop>& loops)
  {
    std::vector<uint32_t> path{ start };
    std::unordered_map<uint32_t, std::size_t> visited{ { start, 0 } };

    for (auto it = next.find(start); it != next.end() && !it->second.empty(); it = next.find(path.back()))
    {
      const uint32_t vertex = it->second.back();
      it->second.pop_back();
      path.push_back(vertex);

      const auto [seen, added] = visited.try_emplace(vertex, path.size() - 1);
      if (added)
      {
        continue;
      }

      const std::size_t from = seen->second;
      loops.push_back(measureLoop(positions, std::span<const uint32_t>(path).subspan(from)));
      for (std::size_t i = from + 1; i + 1 < path.size(); ++i)
      {
        visited.erase(path[i]);
      }

      path.resize(from + 1);
    }

    // Inconsistent winding leaves chains that do not close.
    if (path.size() > 1)
    {
      loops.push_back(measureLoop(positions, path));
    }
  }

  // The openings of a part, without the slivers.
  std::vector<Loop> boundaryLoops(const std::span<const glm::vec3> positions, const Part& part)
  {
    auto boundary = part.boundary;
    std::sort(boundary.begin(), boundary.end());

    Successors next;
    std::map<uint32_t, int> surplus;
    for (const auto& [a, b] : boundary)
    {
      next[a].push_back(b);
      ++surplus[a];
      --surplus[b];
    }

    std::vector<Loop> loops;
    // A chain left open at a shared edge is followed from its head first, so it is measured whole.
    for (const auto& [start, count] : surplus)
    {
      for (int i = 0; i < count; ++i)
      {
        traceLoops(positions, start, next, loops);
      }
    }

    for (const auto& [start, ends] : next)
    {
      while (!ends.empty())
      {
        traceLoops(positions, start, next, loops);
      }
    }

    std::erase_if(loops, [](const Loop& loop) { return loop.area <= sliverRatio * loop.length * loop.length; });

    return loops;
  }

  // The center of a loop and the distance to its farthest vertex.
  std::pair<glm::vec3, float> opening(const std::span<const glm::vec3> positions, const Loop& loop)
  {
    glm::vec3 center(0.0f);
    for (const auto& [a, b] : loop.edges)
    {
      center += positions[a] / static_cast<float>(loop.edges.size());
    }

    float radius = 0.0f;
    for (const auto& [a, b] : loop.edges)
    {
      radius = std::max(radius, glm::distance(positions[a], center));
    }

    return { center, radius };
  }

  // A tube open at both ends: an annulus with one opening at least half as wide as the tube and the other not
  // tiny, so it may taper. Two small holes in a ball have the same topology but are far narrower than it.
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

    const auto [first, firstRadius] = opening(positions, loops[0]);
    const auto [second, secondRadius] = opening(positions, loops[1]);
    const float span = glm::distance(first, second);
    const glm::vec3 axis = span > 0.0f ? (second - first) / span : glm::vec3(0.0f);

    float width = 0.0f;
    for (const uint32_t vertex : vertices)
    {
      width = std::max(width, glm::length(glm::cross(positions[vertex] - first, axis)));
    }

    return std::max(firstRadius, secondRadius) >= width * 0.5f &&
      std::min(firstRadius, secondRadius) >= width * 0.1f;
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

  // The edges around the part's holes, none when its openings are how it is meant to be.
  std::size_t holeEdges(const std::span<const glm::vec3> positions, const std::vector<Triangle>& triangles,
                        const Part& part, const double area)
  {
    // Loose triangles and leaf cards, which come in large numbers.
    if (part.triangles.size() < 3)
    {
      return 0;
    }

    const auto loops = boundaryLoops(positions, part);
    double squared = 0.0;
    std::size_t edges = 0;

    for (const auto& loop : loops)
    {
      if (loop.area > sheetShare * area)
      {
        return 0;
      }

      squared += loop.length * loop.length;
      edges += loop.edges.size();
    }

    return squared >= holeRatio * area || isOpenTube(positions, triangles, part, loops) ? 0 : edges;
  }

  // An inward part inside an outward one is the wall of a cavity, which is meant to face that way.
  std::size_t countInsideOut(const std::vector<Solid>& inward, std::vector<Bounds>& outward)
  {
    if (outward.size() > maxShells)
    {
      // Bounds of one size are ordered by their corners, so the same parts are kept on every run.
      const auto rank = [](const Bounds& b) {
        return std::tuple(glm::distance(b.min, b.max), b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z);
      };
      const auto larger = [&rank](const Bounds& a, const Bounds& b) { return rank(a) > rank(b); };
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
        report.openEdges += holeEdges(positions, triangles, part, solid.area);
      }
      else if (part.closed())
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
