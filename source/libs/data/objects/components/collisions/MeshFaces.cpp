#include "MeshFaces.h"
#include "TriangleEdges.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <tuple>
#include <unordered_map>

namespace {
  constexpr uint32_t none = 0xFFFFFFFFu;
  // How much the pieces' area may differ from the triangles' for them to stand in for them.
  constexpr double areaSlack = 1.0e-4;
  // The edge comparisons one plane may cost before its triangles are left as they are.
  constexpr std::size_t decompositionBudget = 4'000'000;
  // More trapezoids side by side than this is a sheet so riddled that its triangles serve as well.
  constexpr std::size_t maxTrapezoidsAcross = 256;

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
      std::ranges::rotate(key, std::ranges::min_element(key));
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

  // A piece of a group's boundary, in the plane's own two axes.
  struct Segment {
    glm::dvec2 a;
    glm::dvec2 b;
    uint8_t flags;
    uint32_t beyond; // the group across it
    glm::vec3 opposite;
  };

  struct Outline {
    glm::dvec3 origin;
    glm::dvec3 u;
    glm::dvec3 v;
    double tolerance;
    double area = 0.0; // of the triangles
    std::vector<Segment> segments;

    [[nodiscard]] glm::dvec2 flat(const glm::dvec3& point) const
    {
      return { glm::dot(point - origin, u), glm::dot(point - origin, v) };
    }

    [[nodiscard]] glm::vec3 lifted(const glm::dvec2& point) const
    {
      return glm::vec3(origin + u * point.x + v * point.y);
    }
  };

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

  using Loop = std::vector<glm::dvec2>;

  [[nodiscard]] double areaOf(const Loop& loop)
  {
    double twice = 0.0;
    for (std::size_t i = 0; i < loop.size(); ++i)
    {
      const glm::dvec2 a = loop[i] - loop.front();
      const glm::dvec2 b = loop[(i + 1) % loop.size()] - loop.front();
      twice += a.x * b.y - a.y * b.x;
    }

    return twice * 0.5;
  }

  // Distance of the point to the left of the line from a to b.
  [[nodiscard]] double leftOf(const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& point)
  {
    const glm::dvec2 along = b - a;
    const double length = glm::length(along);

    return length > 0.0 ? (along.x * (point.y - a.y) - along.y * (point.x - a.x)) / length : 0.0;
  }

  // Andrew's monotone chain, without the points in the middle of a side.
  [[nodiscard]] Loop hullOf(const Outline& outline)
  {
    Loop points;
    points.reserve(outline.segments.size() * 2);
    for (const Segment& segment : outline.segments)
    {
      points.push_back(segment.a);
      points.push_back(segment.b);
    }
    std::ranges::sort(points, [](const glm::dvec2& a, const glm::dvec2& b)
    {
      return std::tie(a.x, a.y) < std::tie(b.x, b.y);
    });

    Loop hull;
    const auto extend = [&](const glm::dvec2& point, const std::size_t least)
    {
      while (hull.size() > least && leftOf(hull[hull.size() - 2], point, hull.back()) > -outline.tolerance)
      {
        hull.pop_back();
      }
      hull.push_back(point);
    };
    for (const auto& point : points)
    {
      extend(point, 1);
    }
    const std::size_t lower = hull.size();
    for (std::size_t i = points.size(); i-- > 1;)
    {
      extend(points[i - 1], lower);
    }
    if (!hull.empty())
    {
      hull.pop_back();
    }

    return hull;
  }

  [[nodiscard]] bool isOnSide(const Segment& segment, const glm::dvec2& a, const glm::dvec2& b, const double tolerance)
  {
    return std::abs(leftOf(a, b, segment.a)) <= 4.0 * tolerance && std::abs(leftOf(a, b, segment.b)) <= 4.0 * tolerance;
  }

  // The hull as the one face, when the boundary runs all the way along it and nowhere else.
  [[nodiscard]] std::optional<std::vector<Loop>> asHull(const Outline& outline)
  {
    const Loop hull = hullOf(outline);
    if (hull.size() < 3 || std::abs(areaOf(hull) - outline.area) > areaSlack * outline.area ||
        hull.size() * outline.segments.size() > decompositionBudget)
    {
      return std::nullopt;
    }

    for (const Segment& segment : outline.segments)
    {
      bool found = false;
      for (std::size_t i = 0; i < hull.size() && !found; ++i)
      {
        found = isOnSide(segment, hull[i], hull[(i + 1) % hull.size()], outline.tolerance);
      }
      if (!found)
      {
        return std::nullopt;
      }
    }

    return std::vector<Loop>{ hull };
  }

  [[nodiscard]] double heightAt(const Segment& segment, const double x)
  {
    return segment.a.y + (segment.b.y - segment.a.y) * (x - segment.a.x) / (segment.b.x - segment.a.x);
  }

  // A trapezoid between two segments, from one place along u to another.
  struct Trapezoid {
    const Segment* below;
    const Segment* above;
    double from;
    double to;
  };

  [[nodiscard]] bool isSameLine(const Segment& a, const Segment& b, const double tolerance)
  {
    return &a == &b || isOnSide(b, a.a, a.b, tolerance);
  }

  [[nodiscard]] std::vector<double> stationsOf(const Outline& outline)
  {
    std::vector<double> stations;
    stations.reserve(outline.segments.size() * 2);
    for (const Segment& segment : outline.segments)
    {
      stations.push_back(segment.a.x);
      stations.push_back(segment.b.x);
    }
    std::ranges::sort(stations);

    std::size_t kept = 0;
    for (const double station : stations)
    {
      if (kept == 0 || station - stations[kept - 1] > 4.0 * outline.tolerance)
      {
        stations[kept++] = station;
      }
    }
    stations.resize(kept);

    return stations;
  }

  // The stretches inside the outline between two stations. Empty when the boundary does not pair up.
  [[nodiscard]] std::optional<std::vector<Trapezoid>> slabOf(const Outline& outline, const double from, const double to)
  {
    const double middle = (from + to) * 0.5;
    std::vector<std::pair<double, const Segment*>> crossing;
    for (const Segment& segment : outline.segments)
    {
      if (std::min(segment.a.x, segment.b.x) < middle && std::max(segment.a.x, segment.b.x) > middle)
      {
        crossing.emplace_back(heightAt(segment, middle), &segment);
      }
    }
    if (crossing.size() % 2 != 0)
    {
      return std::nullopt;
    }
    std::ranges::sort(crossing, {}, [](const auto& entry) { return entry.first; });

    std::vector<Trapezoid> slab;
    for (std::size_t i = 0; i < crossing.size(); i += 2)
    {
      slab.push_back({ crossing[i].second, crossing[i + 1].second, from, to });
    }

    return slab;
  }

  // Carries each open trapezoid on where the next slab has the same two lines, and finishes the others.
  void join(std::vector<Trapezoid>& open, std::vector<Trapezoid> slab, const double tolerance,
            std::vector<Trapezoid>& done)
  {
    for (const Trapezoid& old : open)
    {
      const auto next = std::ranges::find_if(slab, [&](const Trapezoid& trapezoid)
      {
        return trapezoid.from == old.to && isSameLine(*old.below, *trapezoid.below, tolerance) &&
               isSameLine(*old.above, *trapezoid.above, tolerance);
      });
      if (next == slab.end())
      {
        done.push_back(old);
      }
      else
      {
        next->from = old.from;
      }
    }
    open = std::move(slab);
  }

  [[nodiscard]] Loop loopOf(const Trapezoid& trapezoid, const double tolerance)
  {
    const std::array<glm::dvec2, 4> corners{
      glm::dvec2(trapezoid.from, heightAt(*trapezoid.below, trapezoid.from)),
      glm::dvec2(trapezoid.to, heightAt(*trapezoid.below, trapezoid.to)),
      glm::dvec2(trapezoid.to, heightAt(*trapezoid.above, trapezoid.to)),
      glm::dvec2(trapezoid.from, heightAt(*trapezoid.above, trapezoid.from)) };

    Loop loop;
    for (const auto& corner : corners)
    {
      if (loop.empty() || glm::distance(corner, loop.back()) > 4.0 * tolerance)
      {
        loop.push_back(corner);
      }
    }
    if (loop.size() > 1 && glm::distance(loop.front(), loop.back()) <= 4.0 * tolerance)
    {
      loop.pop_back();
    }

    return loop;
  }

  // A shape that is not convex, such as a floor with a hole, cut into trapezoids.
  [[nodiscard]] std::optional<std::vector<Loop>> asTrapezoids(const Outline& outline)
  {
    const std::vector<double> stations = stationsOf(outline);
    if (stations.size() < 2 || stations.size() * outline.segments.size() > decompositionBudget)
    {
      return std::nullopt;
    }

    std::vector<Trapezoid> open;
    std::vector<Trapezoid> done;
    for (std::size_t i = 0; i + 1 < stations.size(); ++i)
    {
      auto slab = slabOf(outline, stations[i], stations[i + 1]);
      if (!slab || slab->size() > maxTrapezoidsAcross)
      {
        return std::nullopt;
      }
      join(open, std::move(*slab), outline.tolerance, done);
    }
    join(open, {}, outline.tolerance, done);

    std::vector<Loop> loops;
    double area = 0.0;
    for (const Trapezoid& trapezoid : done)
    {
      Loop loop = loopOf(trapezoid, outline.tolerance);
      if (loop.size() >= 3)
      {
        area += areaOf(loop);
        loops.push_back(std::move(loop));
      }
    }
    if (std::abs(area - outline.area) > areaSlack * outline.area)
    {
      return std::nullopt;
    }

    return loops;
  }

  // Cuts a polygon of many corners into fans of fewer.
  [[nodiscard]] std::vector<Loop> limited(std::vector<Loop> loops)
  {
    std::vector<Loop> pieces;
    for (Loop& loop : loops)
    {
      if (loop.size() <= maxMeshFaceCorners)
      {
        pieces.push_back(std::move(loop));
        continue;
      }

      for (std::size_t from = 1; from + 1 < loop.size(); from += maxMeshFaceCorners - 2)
      {
        const std::size_t end = std::min(from + maxMeshFaceCorners - 1, loop.size());
        Loop piece{ loop.front() };
        piece.insert(piece.end(), loop.begin() + static_cast<std::ptrdiff_t>(from),
                     loop.begin() + static_cast<std::ptrdiff_t>(end));
        pieces.push_back(std::move(piece));
      }
    }

    return pieces;
  }

  // The part of a face's side, as fractions of it, that a boundary segment lies along.
  struct Stretch {
    double from;
    double to;
    const Segment* segment;
  };

  [[nodiscard]] std::vector<Stretch> stretchesOf(const Outline& outline, const glm::dvec2& a, const glm::dvec2& b)
  {
    const glm::dvec2 along = b - a;
    const double squared = glm::dot(along, along);
    const double slack = 4.0 * outline.tolerance / std::sqrt(squared);

    std::vector<Stretch> stretches;
    for (const Segment& segment : outline.segments)
    {
      if (!isOnSide(segment, a, b, outline.tolerance))
      {
        continue;
      }

      const double first = glm::dot(segment.a - a, along) / squared;
      const double second = glm::dot(segment.b - a, along) / squared;
      const double from = std::max(std::min(first, second), 0.0);
      const double to = std::min(std::max(first, second), 1.0);
      if (to - from > slack)
      {
        stretches.push_back({ from, to, &segment });
      }
    }
    std::ranges::sort(stretches, {}, [](const Stretch& stretch) { return stretch.from; });

    return stretches;
  }

  // Corners put along one side of a face, each only where what lies across it changes.
  struct Side {
    const Outline& outline;
    MeshFaces& faces;
    glm::dvec2 a;
    glm::dvec2 b;
    bool first = true;
    uint8_t flags = 0;
    uint32_t beyond = none;

    void put(const double at, const Segment* segment)
    {
      const uint8_t nextFlags = segment ? segment->flags : 0;
      const uint32_t nextBeyond = segment ? segment->beyond : none;
      if (!first && nextFlags == flags && nextBeyond == beyond)
      {
        return;
      }
      first = false;
      flags = nextFlags;
      beyond = nextBeyond;
      faces.corners.push_back(outline.lifted(a + (b - a) * at));
      faces.edges.push_back({ flags, segment ? segment->opposite : glm::vec3(0) });
    }
  };

  // One corner for where a side starts, and one more wherever what lies across it changes. Where the boundary has
  // nothing, the side is a cut within the plane.
  void emitSide(const Outline& outline, const glm::dvec2& a, const glm::dvec2& b, MeshFaces& faces)
  {
    const double slack = 4.0 * outline.tolerance / glm::distance(a, b);
    Side side{ outline, faces, a, b };

    double reached = 0.0;
    for (const Stretch& stretch : stretchesOf(outline, a, b))
    {
      if (stretch.from > reached + slack)
      {
        side.put(reached, nullptr);
      }
      if (stretch.to > reached + slack)
      {
        side.put(reached, stretch.segment);
        reached = stretch.to;
      }
    }
    if (reached < 1.0 - slack)
    {
      side.put(reached, nullptr);
    }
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
      auto loops = asHull(outline);
      if (!loops)
      {
        loops = asTrapezoids(outline);
      }
      // Pieces no fewer than the triangles would gain nothing and lose their exact corners.
      if (loops && loops->size() < end - first &&
          loops->size() * outline.segments.size() <= decompositionBudget)
      {
        for (const Loop& loop : limited(std::move(*loops)))
        {
          for (std::size_t i = 0; i < loop.size(); ++i)
          {
            emitSide(outline, loop[i], loop[(i + 1) % loop.size()], faces);
          }
          faces.starts.push_back(static_cast<uint32_t>(faces.corners.size()));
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
