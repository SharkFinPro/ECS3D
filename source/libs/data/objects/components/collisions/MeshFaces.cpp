#include "MeshFaces.h"
#include "MeshOutline.h"
#include "TriangleEdges.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace {
  using meshOutline::Outline;
  using meshOutline::Segment;

  constexpr uint32_t none = 0xFFFFFFFFu;

  struct Source {
    std::span<const glm::vec3> positions;
    std::span<const uint32_t> indices;
    std::span<const uint8_t> flags;
    std::span<const uint32_t> opposite;

    [[nodiscard]] glm::dvec3 corner(const uint32_t triangle, const uint32_t i) const
    {
      return glm::dvec3(positions[indices[3 * triangle + i % 3]]);
    }

    [[nodiscard]] glm::dvec3 areaVector(const uint32_t triangle) const
    {
      return glm::cross(corner(triangle, 1) - corner(triangle, 0), corner(triangle, 2) - corner(triangle, 0));
    }
  };

  // For each triangle edge, the triangle on the other side of it, and for each triangle those covering its edges.
  struct Adjacency {
    std::vector<uint32_t> across;
    std::unordered_multimap<uint32_t, uint32_t> covering;
  };

  [[nodiscard]] uint64_t directed(const uint32_t from, const uint32_t to)
  {
    return static_cast<uint64_t>(from) << 32 | to;
  }

  // The welded ids at the two ends of a triangle's edge.
  [[nodiscard]] std::pair<uint32_t, uint32_t> endsOf(const Source& source, const std::vector<uint32_t>& welded,
                                                     const uint32_t triangle, const uint32_t side)
  {
    return { welded[source.indices[3 * triangle + side]], welded[source.indices[3 * triangle + (side + 1) % 3]] };
  }

  [[nodiscard]] std::unordered_map<uint64_t, uint32_t> edgesOf(const Source& source,
                                                              const std::vector<uint32_t>& welded,
                                                              const std::vector<bool>& used)
  {
    std::unordered_map<uint64_t, uint32_t> edges;
    edges.reserve(source.indices.size());
    for (uint32_t t = 0; t < used.size(); ++t)
    {
      for (uint32_t side = 0; used[t] && side < 3; ++side)
      {
        const auto [from, to] = endsOf(source, welded, t, side);
        edges.try_emplace(directed(from, to), t);
      }
    }

    return edges;
  }

  [[nodiscard]] Adjacency adjacencyOf(const Source& source, const std::vector<uint32_t>& welded,
                                      const std::vector<bool>& used,
                                      const std::span<const std::pair<uint32_t, uint32_t>> covering)
  {
    const auto edges = edgesOf(source, welded, used);
    Adjacency adjacency{ std::vector<uint32_t>(source.indices.size(), none), {} };
    for (uint32_t t = 0; t < used.size(); ++t)
    {
      for (uint32_t side = 0; used[t] && side < 3; ++side)
      {
        const auto [from, to] = endsOf(source, welded, t, side);
        const auto other = edges.find(directed(to, from));
        if ((source.flags[t] & outerEdgeBit(side)) == 0 && source.opposite[3 * t + side] != noOppositeVertex &&
            other != edges.end())
        {
          adjacency.across[3 * t + side] = other->second;
        }
      }
    }
    for (const auto& [triangle, other] : covering)
    {
      adjacency.covering.emplace(triangle, other);
      adjacency.covering.emplace(other, triangle);
    }

    return adjacency;
  }

  // Which triangles stand for themselves: with area, and not a copy of an earlier one.
  [[nodiscard]] std::vector<bool> usedTriangles(const Source& source, const std::vector<uint32_t>& welded)
  {
    const std::size_t count = source.indices.size() / 3;
    std::vector<std::pair<std::array<uint32_t, 3>, uint32_t>> keys;
    keys.reserve(count);
    for (uint32_t t = 0; t < count; ++t)
    {
      if (!hasArea(glm::vec3(source.corner(t, 0)), glm::vec3(source.corner(t, 1)), glm::vec3(source.corner(t, 2))))
      {
        continue;
      }

      std::array<uint32_t, 3> key{ welded[source.indices[3 * t]], welded[source.indices[3 * t + 1]],
                                   welded[source.indices[3 * t + 2]] };
      std::rotate(key.begin(), std::ranges::min_element(key), key.end());
      keys.emplace_back(key, t);
    }
    std::ranges::sort(keys);

    std::vector<bool> used(count, false);
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
      used[keys[i].second] = i == 0 || keys[i].first != keys[i - 1].first;
    }

    return used;
  }

  // The plane a group of triangles lies in, and how far from it rounding can put a corner.
  struct Plane {
    glm::dvec3 origin;
    glm::dvec3 normal;
    double tolerance;
    double size; // of the triangle it was taken from: further off than this, its normal is that much less sure
  };

  [[nodiscard]] Plane planeOf(const Source& source, const uint32_t triangle)
  {
    const glm::dvec3 a = source.corner(triangle, 0);
    const glm::dvec3 b = source.corner(triangle, 1);
    const glm::dvec3 c = source.corner(triangle, 2);
    const glm::dvec3 far = glm::max(glm::abs(a), glm::max(glm::abs(b), glm::abs(c)));
    const double size = std::max(glm::distance(a, b), glm::distance(a, c));

    return { a, glm::normalize(source.areaVector(triangle)),
             size * 1.0e-6 + std::max({ far.x, far.y, far.z }) * 2.4e-7, size };
  }

  [[nodiscard]] bool liesIn(const Source& source, const uint32_t triangle, const Plane& plane)
  {
    for (uint32_t i = 0; i < 3; ++i)
    {
      const glm::dvec3 off = source.corner(triangle, i) - plane.origin;
      if (std::abs(glm::dot(off, plane.normal)) > plane.tolerance * (1.0 + glm::length(off) / plane.size))
      {
        return false;
      }
    }

    return glm::dot(source.areaVector(triangle), plane.normal) > 0.0;
  }

  // Groups of triangles joined edge to edge in one plane, the largest triangle of each first so that its plane is the
  // surest.
  struct Planes {
    std::vector<uint32_t> of;      // the group of each triangle
    std::vector<uint32_t> members; // the triangles, group by group
    std::vector<uint32_t> starts{ 0 };
    std::vector<Plane> planes;
  };

  // The plane through all of the triangles, which one small one of them far from the origin gives only roughly.
  [[nodiscard]] Plane fitted(const Source& source, Plane plane, const std::span<const uint32_t> members)
  {
    glm::dvec3 normal(0.0);
    glm::dvec3 middle(0.0);
    double total = 0.0;
    for (const uint32_t triangle : members)
    {
      const glm::dvec3 area = source.areaVector(triangle);
      const double weight = glm::length(area);
      normal += area;
      middle += (source.corner(triangle, 0) + source.corner(triangle, 1) + source.corner(triangle, 2)) * (weight / 3.0);
      total += weight;
    }
    plane.origin = middle / total;
    plane.normal = glm::normalize(normal);

    return plane;
  }

  void flood(const Source& source, const Adjacency& adjacency, const std::vector<bool>& used, const uint32_t seed,
             Planes& planes)
  {
    const auto group = static_cast<uint32_t>(planes.planes.size());
    const Plane plane = planeOf(source, seed);
    const auto take = [&](const uint32_t triangle)
    {
      if (triangle != none && used[triangle] && planes.of[triangle] == none && liesIn(source, triangle, plane))
      {
        planes.of[triangle] = group;
        planes.members.push_back(triangle);
      }
    };

    planes.of[seed] = group;
    planes.members.push_back(seed);
    for (std::size_t next = planes.members.size() - 1; next < planes.members.size(); ++next)
    {
      const uint32_t triangle = planes.members[next];
      for (uint32_t side = 0; side < 3; ++side)
      {
        take(adjacency.across[3 * triangle + side]);
      }
      const auto [begin, end] = adjacency.covering.equal_range(triangle);
      for (auto it = begin; it != end; ++it)
      {
        take(it->second);
      }
    }

    planes.planes.push_back(fitted(source, plane, std::span(planes.members).subspan(planes.starts.back())));
    planes.starts.push_back(static_cast<uint32_t>(planes.members.size()));
  }

  [[nodiscard]] Planes planesOf(const Source& source, const Adjacency& adjacency, const std::vector<bool>& used)
  {
    std::vector<std::pair<double, uint32_t>> seeds;
    for (uint32_t t = 0; t < used.size(); ++t)
    {
      if (used[t])
      {
        seeds.emplace_back(-glm::length(source.areaVector(t)), t);
      }
    }
    std::ranges::sort(seeds);

    Planes planes;
    planes.of.assign(used.size(), none);
    for (const auto& [area, seed] : seeds)
    {
      if (planes.of[seed] == none)
      {
        flood(source, adjacency, used, seed, planes);
      }
    }

    return planes;
  }

  [[nodiscard]] Segment segmentOf(const Source& source, const Outline& outline, const Planes& planes,
                                  const Adjacency& adjacency, const uint32_t triangle, const uint32_t side)
  {
    const uint8_t outer = (source.flags[triangle] & outerEdgeBit(side)) != 0 ? outerEdgeBit(0) : 0;
    const uint8_t convex = (source.flags[triangle] & convexEdgeBit(side)) != 0 ? convexEdgeBit(0) : 0;
    const uint32_t across = adjacency.across[3 * triangle + side];
    const uint32_t far = source.opposite[3 * triangle + side];

    return { outline.flat(source.corner(triangle, side)), outline.flat(source.corner(triangle, side + 1)),
             static_cast<uint8_t>(outer | convex), across == none ? none : planes.of[across],
             far == noOppositeVertex ? glm::vec3(0) : source.positions[far] };
  }

  // The edges of the group with nothing of the group beyond them. The frame runs along the longest, so that a
  // rectangle comes out square to it.
  [[nodiscard]] Outline outlineOf(const Source& source, const Planes& planes, const Adjacency& adjacency,
                                  const uint32_t group)
  {
    const Plane& plane = planes.planes[group];
    const std::span members(planes.members.data() + planes.starts[group],
                            planes.starts[group + 1] - planes.starts[group]);

    std::vector<std::pair<uint32_t, uint32_t>> open;
    double area = 0.0;
    glm::dvec3 longest(0.0);
    for (const uint32_t triangle : members)
    {
      area += 0.5 * glm::length(source.areaVector(triangle));
      for (uint32_t side = 0; side < 3; ++side)
      {
        const uint32_t across = adjacency.across[3 * triangle + side];
        const bool covered = (source.flags[triangle] & outerEdgeBit(side)) == 0 &&
                             source.opposite[3 * triangle + side] == noOppositeVertex;
        if (covered || (across != none && planes.of[across] == group))
        {
          continue;
        }

        open.emplace_back(triangle, side);
        const glm::dvec3 run = source.corner(triangle, side + 1) - source.corner(triangle, side);
        longest = glm::dot(run, run) > glm::dot(longest, longest) ? run : longest;
      }
    }

    Outline outline{ plane.origin, {}, {}, plane.tolerance, area, {} };
    outline.u = glm::dot(longest, longest) > 0.0 ? glm::normalize(longest)
                                                 : glm::normalize(source.corner(members[0], 1) - plane.origin);
    outline.v = glm::cross(plane.normal, outline.u);
    outline.segments.reserve(open.size());
    for (const auto& [triangle, side] : open)
    {
      outline.segments.push_back(segmentOf(source, outline, planes, adjacency, triangle, side));
    }

    return outline;
  }

  void emitTriangle(const Source& source, const uint32_t triangle, MeshFaces& faces)
  {
    for (uint32_t side = 0; side < 3; ++side)
    {
      const uint8_t outer = (source.flags[triangle] & outerEdgeBit(side)) != 0 ? outerEdgeBit(0) : 0;
      const uint8_t convex = (source.flags[triangle] & convexEdgeBit(side)) != 0 ? convexEdgeBit(0) : 0;
      const uint32_t far = source.opposite[3 * triangle + side];
      faces.corners.push_back(source.positions[source.indices[3 * triangle + side]]);
      faces.edges.push_back({ static_cast<uint8_t>(outer | convex),
                              far == noOppositeVertex ? glm::vec3(0) : source.positions[far] });
    }
    faces.starts.push_back(static_cast<uint32_t>(faces.corners.size()));
  }

  void emitPlane(const Source& source, const Planes& planes, const Adjacency& adjacency, const uint32_t group,
                 MeshFaces& faces)
  {
    const uint32_t first = planes.starts[group];
    const uint32_t end = planes.starts[group + 1];
    if (end - first > 1)
    {
      const Outline outline = outlineOf(source, planes, adjacency, group);
      if (const auto loops = meshOutline::convexPieces(outline, end - first))
      {
        for (const auto& loop : *loops)
        {
          meshOutline::emitFace(outline, loop, faces);
        }

        return;
      }
    }

    for (uint32_t i = first; i < end; ++i)
    {
      emitTriangle(source, planes.members[i], faces);
    }
  }
}

MeshFaces buildMeshFaces(const std::span<const glm::vec3> positions, const std::span<const uint32_t> indices,
                         const std::span<const uint8_t> flags, const std::span<const uint32_t> opposite,
                         const std::span<const std::pair<uint32_t, uint32_t>> covering)
{
  const Source source{ positions, indices, flags, opposite };
  const std::vector<uint32_t> welded = weldPositions(positions);
  const std::vector<bool> used = usedTriangles(source, welded);
  const Adjacency adjacency = adjacencyOf(source, welded, used, covering);
  const Planes planes = planesOf(source, adjacency, used);

  MeshFaces faces;
  for (uint32_t group = 0; group < planes.planes.size(); ++group)
  {
    emitPlane(source, planes, adjacency, group, faces);
  }

  return faces;
}
