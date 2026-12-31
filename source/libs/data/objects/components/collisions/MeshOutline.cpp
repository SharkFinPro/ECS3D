#include "MeshOutline.h"
#include <glm/common.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace {
  using meshOutline::Loop;
  using meshOutline::Outline;
  using meshOutline::Segment;

  constexpr uint32_t none = 0xFFFFFFFFu;
  // How much the pieces' area may differ from the triangles' for them to stand in for them.
  constexpr double areaSlack = 1.0e-4;
  // The edge comparisons one plane may cost before its triangles are left as they are.
  constexpr std::size_t decompositionBudget = 4'000'000;
  // More trapezoids side by side than this is a sheet so riddled that its triangles serve as well.
  constexpr std::size_t maxTrapezoidsAcross = 256;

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

  // Whether every rim and ridge of the outline runs along a side of some piece. A trapezoid's sides take one
  // segment's line, which carried far enough leaves the others, and those would pass for cuts within the plane.
  [[nodiscard]] bool keepsEdges(const std::vector<Loop>& loops, const Outline& outline)
  {
    const auto hasSide = [&](const Segment& segment)
    {
      const glm::dvec2 middle = (segment.a + segment.b) * 0.5;

      return std::ranges::any_of(loops, [&](const Loop& loop)
      {
        for (std::size_t i = 0; i < loop.size(); ++i)
        {
          const glm::dvec2& a = loop[i];
          const glm::dvec2& b = loop[(i + 1) % loop.size()];
          if (isOnSide(segment, a, b, outline.tolerance) && glm::dot(middle - a, middle - b) <= 0.0)
          {
            return true;
          }
        }

        return false;
      });
    };

    return std::ranges::all_of(outline.segments,
                               [&](const Segment& segment) { return segment.flags == 0 || hasSide(segment); });
  }
}

namespace meshOutline {
  std::optional<std::vector<Loop>> convexPieces(const Outline& outline, const std::size_t triangles)
  {
    auto loops = asHull(outline);
    if (!loops)
    {
      loops = asTrapezoids(outline);
    }
    // Pieces no fewer than the triangles would gain nothing and lose their exact corners.
    if (!loops || loops->size() >= triangles || loops->size() * outline.segments.size() > decompositionBudget ||
        !keepsEdges(*loops, outline))
    {
      return std::nullopt;
    }

    return limited(std::move(*loops));
  }

  void emitFace(const Outline& outline, const Loop& loop, MeshFaces& faces)
  {
    for (std::size_t i = 0; i < loop.size(); ++i)
    {
      emitSide(outline, loop[i], loop[(i + 1) % loop.size()], faces);
    }
    faces.starts.push_back(static_cast<uint32_t>(faces.corners.size()));
  }
}
