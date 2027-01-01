#include "MeshTouch.h"
#include "MeshBody.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>

namespace collisions::detail {
  namespace {
    // Whether the axis is the better of the two answers. Directions equally short are told apart by themselves, so
    // their order does not count.
    [[nodiscard]] bool isShorter(const Face& face, const glm::vec3& axis, const float depth,
                                 const std::pair<glm::vec3, float>& best, const float alongFace)
    {
      if (depth < best.second - depthTie)
      {
        return depth < alongFace - detail::dedupeDistance;
      }

      return best.first != face.normal && depth <= best.second + depthTie &&
             std::make_tuple(axis.x, axis.y, axis.z) > std::make_tuple(best.first.x, best.first.y, best.first.z);
    }

    // A rim's curve has a way off between the listed ones, so those are searched about for a shorter.
    void refine(const Query& query, const Face& face, std::pair<glm::vec3, float>& best)
    {
      for (float step = 0.2f; step > 2e-3f; step *= 0.5f)
      {
        const glm::vec3 seed = std::abs(best.first.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
        const glm::vec3 side = glm::normalize(glm::cross(best.first, seed));
        const glm::vec3 other = glm::cross(best.first, side);
        for (const glm::vec3& turn : { side, -side, other, -other })
        {
          const glm::vec3 axis = glm::normalize(best.first + turn * step);
          const float depth = depthAlong(query.body, face.corners, axis);
          if (depth < best.second - depthTie && isAllowed(face, axis))
          {
            best = { axis, depth };
          }
        }
      }
    }

    // The least move that takes the body off the triangle, over the face's normal and the directions its edges allow.
    [[nodiscard]] std::pair<glm::vec3, float> shortestWayOff(const Query& query, const Face& face)
    {
      const float alongFace = depthAlong(query.body, face.corners, face.normal);
      std::pair<glm::vec3, float> best{ face.normal, alongFace };
      // With no outer edge every other direction leans over an inner one.
      if (!hasOuterEdge(face))
      {
        return best;
      }

      query.body.axes(face.corners, face.normal, query.scratch.axes);
      for (const auto& axis : query.scratch.axes)
      {
        const float depth = depthAlong(query.body, face.corners, axis);
        if (isShorter(face, axis, depth, best, alongFace) && isAllowed(face, axis))
        {
          best = { axis, depth };
        }
      }
      if (query.body.hasRim())
      {
        refine(query, face, best);
      }

      return best;
    }

    // Whether the point lies on the edge.
    [[nodiscard]] bool isOnEdge(const Face& face, const size_t edge, const glm::vec3& point)
    {
      const glm::vec3 on = detail::closestPointOnSegment(point, face.corner(edge), face.corner(edge + 1));

      return glm::distance(point, on) < 10.0f * detail::dedupeDistance;
    }

    // The direction a face pushes along toward its nearest point to the body. Empty when that is over an inner edge
    // the body is past, which is the neighbor's to answer.
    [[nodiscard]] std::optional<glm::vec3> limited(const Face& face, const detail::Nearest& nearest)
    {
      glm::vec3 direction = nearest.normal;
      for (size_t edge = 0; edge < face.corners.size(); ++edge)
      {
        if (face.edges[edge].outer || !isOnEdge(face, edge, nearest.point))
        {
          continue;
        }

        if (!allows(face, edge, nearest.normal))
        {
          return std::nullopt;
        }
        if (glm::dot(nearest.normal, outwardOf(face, edge)) > 0.0f)
        {
          direction = face.normal;
        }
      }

      return glm::dot(direction, face.normal) > 0.99999f ? face.normal : direction;
    }

    void addPoint(const Query& query, const Touch& touch, const glm::vec3& point, const float depth)
    {
      auto& points = query.scratch.points;
      const bool known = std::any_of(points.begin() + static_cast<std::ptrdiff_t>(touch.first), points.end(),
                                     [&point](const Candidate& kept)
      {
        return glm::distance(kept.point, point) < detail::dedupeDistance;
      });
      if (!known)
      {
        points.push_back({ point, std::min(depth, touch.depth) });
      }
    }

    // Cuts the scratch polygon down to what lies on the inward side of the plane through origin.
    void clipBy(Scratch& scratch, const glm::vec3& origin, const glm::vec3& inward)
    {
      auto& input = scratch.polygon;
      auto& output = scratch.clipped;
      output.clear();
      for (size_t i = 0; i < input.size(); ++i)
      {
        const glm::vec3& current = input[i];
        const glm::vec3& next = input[(i + 1) % input.size()];
        const float here = glm::dot(inward, current - origin);
        const float there = glm::dot(inward, next - origin);
        if (here >= -detail::dedupeDistance)
        {
          output.push_back(current);
        }
        if ((here > detail::dedupeDistance && there < -detail::dedupeDistance) ||
            (here < -detail::dedupeDistance && there > detail::dedupeDistance))
        {
          output.push_back(current + (next - current) * (here / (here - there)));
        }
      }
      input.swap(output);
    }

    // The part of the body's facing side that lies over the triangle.
    void addFacePoints(const Query& query, const Face& face, const Touch& touch)
    {
      auto& polygon = query.scratch.polygon;
      const auto& feature = query.body.feature(face.normal);
      polygon.assign(feature.begin(), feature.end());
      for (size_t edge = 0; edge < face.corners.size() && !polygon.empty(); ++edge)
      {
        clipBy(query.scratch, face.corner(edge), -outwardOf(face, edge));
      }

      for (const auto& point : polygon)
      {
        addPoint(query, touch, point, -glm::dot(point - face.corner(0), face.normal));
      }
    }

    // Cuts the scratch polygon down to what the body's side covers along the normal.
    void clipToSide(Scratch& scratch, const std::vector<glm::vec3>& side, const glm::vec3& normal)
    {
      auto& polygon = scratch.polygon;
      for (size_t i = 0; i < side.size() && !polygon.empty(); ++i)
      {
        // Square to the normal, the direction the points are then taken to the body's side along.
        const glm::vec3 inward = glm::cross(normal, side[(i + 1) % side.size()] - side[i]);
        const float winding = glm::dot(inward, side[(i + 2) % side.size()] - side[i]);
        clipBy(scratch, side[i], glm::normalize(winding < 0.0f ? -inward : inward));
      }
    }

    // Where the face, or its edge that leads along the normal, runs across the body's facing side.
    void addEdgePoints(const Query& query, const Face& face, const Touch& touch)
    {
      const auto edge = leadingEdge(face, touch.normal, detail::dedupeDistance);
      const auto& feature = query.body.feature(touch.normal);
      if (feature.size() < 3)
      {
        return;
      }

      const glm::vec3 across = glm::normalize(glm::cross(feature[1] - feature[0], feature[2] - feature[0]));
      const float facing = glm::dot(touch.normal, across);
      if (!(std::abs(facing) > 0.5f))
      {
        return;
      }

      auto& polygon = query.scratch.polygon;
      polygon.assign(face.corners.begin(), face.corners.end());
      if (edge && glm::distance((*edge)[0], (*edge)[1]) > detail::dedupeDistance)
      {
        polygon.assign(edge->begin(), edge->end());
      }
      clipToSide(query.scratch, feature, touch.normal);

      for (const auto& point : polygon)
      {
        const glm::vec3 on = point - touch.normal * (glm::dot(point - feature[0], across) / facing);
        addPoint(query, touch, on, glm::dot(point - on, touch.normal));
      }
    }

    [[nodiscard]] Touch startTouch(const Query& query, const Face& face, const glm::vec3& normal, const float depth)
    {
      auto& corners = query.scratch.corners;
      const Touch touch{ normal, depth, query.scratch.points.size(), 0, corners.size(), face.corners.size(),
                         normal != face.normal };
      corners.insert(corners.end(), face.corners.begin(), face.corners.end());

      return touch;
    }

    // witness is a point of the body's surface to stand in when its sides give none, or lie less deep.
    [[nodiscard]] Touch touchOf(const Query& query, const Face& face, const glm::vec3& normal, const float depth,
                                const glm::vec3& witness)
    {
      auto& points = query.scratch.points;
      Touch touch = startTouch(query, face, normal, depth);
      if (normal == face.normal)
      {
        addFacePoints(query, face, touch);
      }
      else
      {
        addEdgePoints(query, face, touch);
      }

      float deepest = std::numeric_limits<float>::lowest();
      for (size_t i = touch.first; i < points.size(); ++i)
      {
        deepest = std::max(deepest, points[i].depth);
      }
      if (!(deepest >= depth - detail::dedupeDistance))
      {
        addPoint(query, touch, witness, depth);
      }

      touch.count = points.size() - touch.first;

      return touch;
    }

    void report(const Query& query, const Face& face, const glm::vec3& normal, const float depth,
                const glm::vec3& witness)
    {
      query.scratch.touches.push_back(touchOf(query, face, normal, depth, witness));
    }

    // How far under a face, and how steeply (the tangent of 5 degrees), a body sliding up to its rim is level with it.
    constexpr float levelDepth = 0.02f;
    constexpr float levelSlope = 0.0875f;

    // Whether the body slides, about level, at a face from beside it, with direction leaning over the rim: as onto
    // a second mesh flush with the one it is on, which this mesh knows nothing of. The rim is then no wall.
    [[nodiscard]] bool slidesOnto(const Query& query, const Face& face, const glm::vec3& direction, const float height,
                                  const float away)
    {
      const glm::vec3 aside = direction - face.normal * glm::dot(direction, face.normal);
      const float length = glm::length(aside);
      if (!(height >= -(levelDepth + levelSlope * away)) || !(length > leanTolerance))
      {
        return false;
      }

      const float along = -glm::dot(query.sweep, aside) / length;
      const float into = -glm::dot(query.sweep, face.normal);

      return along > 0.0f && into <= levelDepth + levelSlope * along;
    }

    // The body overlaps the triangle.
    void collectOverlap(const Query& query, const Face& face, const float height)
    {
      const auto [normal, depth] = shortestWayOff(query, face);
      if (depth > 0.0f)
      {
        const bool level = slidesOnto(query, face, normal, height, 0.0f);
        const glm::vec3 way = level ? face.normal : normal;
        report(query, face, way, level ? -height : depth, query.body.surfacePoint(-way));
      }
    }

    // A direction the body is apart from the triangle along, by gap now.
    struct Parting {
      glm::vec3 axis;
      float gap;
      float closes; // how many sweeps until they meet along it
      float left;   // the gap after one
    };

    [[nodiscard]] Parting partingAlong(const Query& query, const glm::vec3& axis, const float gap)
    {
      const float into = -glm::dot(query.sweep, axis);

      return { axis, gap, into > 1e-9f ? gap / into : std::numeric_limits<float>::max(), gap - into };
    }

    [[nodiscard]] bool closesLater(const Parting& a, const Parting& b)
    {
      return a.closes > b.closes + depthTie || (a.closes >= b.closes - depthTie && a.left > b.left + depthTie);
    }

    // Of the directions that part the two, the one the sweep closes last: where they would meet. Any other would
    // hold the body off a triangle it goes past.
    [[nodiscard]] Parting lastToClose(const Query& query, const Face& face, const Parting& nearest, const float height)
    {
      Parting last = nearest;
      const auto offer = [&](const Parting& parting)
      {
        if (closesLater(parting, last))
        {
          last = parting;
        }
      };
      if (height >= 0.0f)
      {
        offer(partingAlong(query, face.normal, height));
      }

      auto& axes = query.scratch.axes;
      query.body.axes(face.corners, face.normal, axes);
      for (const auto& axis : axes)
      {
        const float gap = -depthAlong(query.body, face.corners, axis);
        if (gap > 0.0f && isAllowed(face, axis))
        {
          offer(partingAlong(query, axis, gap));
        }
      }

      return last;
    }

    // The point itself where the body's side, an edge or a convex polygon, covers it, else the side's nearest.
    [[nodiscard]] glm::vec3 nearestOfSide(const std::vector<glm::vec3>& side, const glm::vec3& axis,
                                          const glm::vec3& point)
    {
      glm::vec3 nearest = side.front();
      float winding = 0.0f;
      bool inside = side.size() > 2;
      for (size_t i = 0; i < side.size(); ++i)
      {
        const glm::vec3& a = side[i];
        const glm::vec3& b = side[(i + 1) % side.size()];
        const float turn = glm::dot(glm::cross(b - a, point - a), axis);
        inside = inside && !(turn * winding < 0.0f);
        winding = winding == 0.0f ? turn : winding;

        const glm::vec3 on = detail::closestPointOnSegment(point, a, b);
        if (glm::distance(on, point) < glm::distance(nearest, point))
        {
          nearest = on;
        }
      }

      return inside ? point : nearest;
    }

    // The body's point that reaches the face when the two meet along axis.
    [[nodiscard]] glm::vec3 meetingPoint(const Query& query, const Face& face, const Parting& parting)
    {
      const glm::vec3 moved = query.sweep * std::min(parting.closes, 1.0f);
      const auto& feature = query.body.feature(parting.axis);
      const glm::vec3 middle = std::accumulate(feature.begin(), feature.end(), glm::vec3(0)) /
                               static_cast<float>(feature.size());

      const auto ahead = leadingEdge(face, parting.axis, 1e-3f);
      if (!ahead || feature.size() == 1)
      {
        return middle;
      }

      // Where the face's part that leads is, brought back to the body as it is now and onto its side.
      const auto& [first, second] = *ahead;
      glm::vec3 point = (glm::distance(first, second) > 1e-3f
                           ? detail::closestPointOnSegment(middle + moved, first, second)
                           : first) - moved;
      const glm::vec3 across = feature.size() > 2
                                 ? glm::normalize(glm::cross(feature[1] - feature[0], feature[2] - feature[0]))
                                 : parting.axis;
      const float facing = glm::dot(parting.axis, across);
      if (std::abs(facing) > 0.5f)
      {
        point -= parting.axis * (glm::dot(point - feature[0], across) / facing);
      }

      return nearestOfSide(feature, parting.axis, point);
    }

    // What of the body's side lies over the face, when the nearest point is the neighbor's to answer: a side all but
    // parallel to them is nearest one of the two and rests on both.
    void reportOverFace(const Query& query, const Face& face, const float height)
    {
      auto& points = query.scratch.points;
      Touch touch = startTouch(query, face, face.normal, -height);
      addFacePoints(query, face, touch);
      touch.count = points.size() - touch.first;
      if (touch.count == 0)
      {
        return;
      }

      const auto added = points.begin() + static_cast<std::ptrdiff_t>(touch.first);
      touch.depth = std::ranges::max_element(added, points.end(), {}, &Candidate::depth)->depth;
      query.scratch.touches.push_back(touch);
    }

    void reportApart(const Query& query, const Face& face, const detail::Nearest& nearest, const float height)
    {
      const auto direction = limited(face, nearest);
      if (!direction)
      {
        if (glm::dot(nearest.normal, face.normal) >= sameDirectionCosine)
        {
          reportOverFace(query, face, height);
        }

        return;
      }

      const Parting along = partingAlong(query, *direction, nearest.distance);
      const glm::vec3 witness = *direction == nearest.normal ? nearest.point + nearest.normal * nearest.distance
                                                             : query.body.surfacePoint(-*direction);
      // A plane the sweep stops short of holds nothing back.
      if (!(along.left < 0.0f))
      {
        report(query, face, *direction, -nearest.distance, witness);

        return;
      }

      // Holds its height and no more: a body not yet over the face is not touching it.
      if (slidesOnto(query, face, *direction, height,
                     glm::distance(query.body.surfacePoint(-face.normal), nearest.point)))
      {
        report(query, face, face.normal, std::min(-height, 0.0f), query.body.surfacePoint(-face.normal));
        return;
      }

      const Parting last = lastToClose(query, face, along, height);
      report(query, face, last.axis, -last.gap,
             last.axis == along.axis ? witness : meetingPoint(query, face, last));
    }

    // Whether the body's middle, now behind the face, got there through it on the move that brought it here.
    [[nodiscard]] bool cameThrough(const Query& query, const Face& face)
    {
      const glm::vec3 from = query.body.center() - query.arrival;
      const float before = glm::dot(from - face.corner(0), face.normal);
      const float after = glm::dot(query.body.center() - face.corner(0), face.normal);

      return before > 0.0f && after <= 0.0f && isOver(face, from + query.arrival * (before / (before - after)));
    }
  }

  void collectFace(const Query& query, const Face& face)
  {
    ++query.scratch.looked;
    const bool behind = !(glm::dot(query.body.center() - face.corner(0), face.normal) > 0.0f);
    if (behind && !cameThrough(query, face))
    {
      return;
    }

    const glm::vec3 lowest = query.body.surfacePoint(-face.normal);
    const float height = glm::dot(lowest - face.corner(0), face.normal);
    if (!(height <= query.reach))
    {
      return;
    }

    // With a lowest point over the triangle the face's own plane is the nearest, whichever such point it is. A body
    // that came through goes back the way it came: the nearest point from behind would push it on out of the back.
    if (behind || (isOver(face, lowest) && (height >= 0.0f || !hasOuterEdge(face))))
    {
      report(query, face, face.normal, -height, lowest);

      return;
    }

    const auto nearest = query.body.closest(face.corners);
    if (!nearest)
    {
      collectOverlap(query, face, height);
    }
    else if (nearest->distance <= query.reach)
    {
      reportApart(query, face, *nearest, height);
    }
  }
}
