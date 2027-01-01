#include "MeshTouch.h"
#include "MeshBody.h"
#include "MeshTouchPoints.h"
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

    void report(const Query& query, const Face& face, const glm::vec3& normal, const float depth,
                const glm::vec3& witness)
    {
      query.scratch.touches.push_back(touchOf(query, face, normal, depth, witness));
    }

    // How far under a face, and how steeply (the tangent of 5 degrees), a body sliding up to its rim is level with it.
    constexpr float levelDepth = 0.02f;
    constexpr float levelSlope = 0.0875f;
    // The least a body moves along a face in a tick to be sliding onto it. A resting one drifts by less.
    constexpr float slidingSpeed = 0.002f;
    // The highest lip a body is lifted onto rather than stopped at.
    constexpr float lipHeight = 0.205f;
    // A ridge turned this far or more, or an open rim, may be the top of a lip. Rough ground's folds are not.
    constexpr float lipFold = 0.7072f;
    // The least a direction points up, along y, to be more up than sideways.
    constexpr float upward = 0.7072f;

    // How far under a face a body away from its rim may be and still be level with it: more the further beside the
    // rim it is, but never more than a lip.
    [[nodiscard]] bool isLevel(const float height, const float beside)
    {
      return height >= -std::min(levelDepth + levelSlope * beside, lipHeight);
    }

    // Whether the sweep runs along the face, and not just by the drift of a resting body.
    [[nodiscard]] bool isSliding(const Query& query, const Face& face)
    {
      return glm::length(query.sweep - face.normal * glm::dot(query.sweep, face.normal)) > slidingSpeed;
    }

    // Whether the sweep comes down on the face no more steeply than the level slope allows for its run along it.
    [[nodiscard]] bool comesDownGently(const Query& query, const Face& face)
    {
      const float into = -glm::dot(query.sweep, face.normal);

      return into <= levelDepth + levelSlope * glm::length(query.sweep + face.normal * into);
    }

    // Whether direction leans off the face's normal, over its rim.
    [[nodiscard]] bool leansOver(const Face& face, const glm::vec3& direction)
    {
      return glm::length(direction - face.normal * glm::dot(direction, face.normal)) > leanTolerance;
    }

    // Whether the body slides, about level, at a face from beside it: as onto a second mesh flush with the one it is
    // on, which this mesh knows nothing of. The rim is then no wall. A body above a wall's top, or below its bottom,
    // is not beside it: taken as such, the wall's side holds it off a ledge it should rest on.
    [[nodiscard]] bool comesFromBeside(const Query& query, const Face& face, const glm::vec3& direction)
    {
      const glm::vec3 aside = direction - face.normal * glm::dot(direction, face.normal);

      return isSliding(query, face) && leansOver(face, direction) && std::abs(aside.y) < upward * glm::length(aside) &&
             glm::dot(query.sweep, aside) < 0.0f && comesDownGently(query, face);
    }

    // Whether the body's near side is level with a rim's point. Both how far under the face it is and how far beside
    // the rim are taken where its underside is nearest the rim, so its size is in neither.
    [[nodiscard]] bool isLevelBeside(const Query& query, const Face& face, const glm::vec3& direction,
                                     const glm::vec3& rim)
    {
      const glm::vec3 out = glm::normalize(direction - face.normal * glm::dot(direction, face.normal));
      const glm::vec3 near = query.body.surfacePoint(-glm::normalize(face.normal + out * levelSlope));

      return isLevel(glm::dot(near - face.corner(0), face.normal), std::max(glm::dot(near - rim, out), 0.0f));
    }

    [[nodiscard]] bool isOnLipRim(const Face& face, const glm::vec3& point)
    {
      for (size_t edge = 0; edge < face.corners.size(); ++edge)
      {
        if (face.edges[edge].outer && face.edges[edge].fold < lipFold && isOnEdge(face, edge, point))
        {
          return true;
        }
      }

      return false;
    }

    // The body overlaps the triangle.
    void collectOverlap(const Query& query, const Face& face, const float height)
    {
      const auto [normal, depth] = shortestWayOff(query, face);
      if (depth > 0.0f)
      {
        const bool level = isLevel(height, 0.0f) && comesFromBeside(query, face, normal);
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

    // A lip lower than the move goes past it is climbed, as box colliders' overlap would have it. Level with the
    // face, a body only holds its height: not yet over it, it is not touching it. False when it does neither.
    [[nodiscard]] bool reportOntoFace(const Query& query, const Face& face, const Parting& along,
                                      const glm::vec3& rim, const float height)
    {
      if (!comesFromBeside(query, face, along.axis))
      {
        return false;
      }

      const bool lip = height < 0.0f && -height <= lipHeight && -height < -along.left &&
                       glm::dot(query.sweep, face.normal) <= 0.0f && isOnLipRim(face, rim);
      if (!lip && !isLevelBeside(query, face, along.axis, rim))
      {
        return false;
      }

      report(query, face, face.normal, lip ? -height : std::min(-height, 0.0f),
             query.body.surfacePoint(-face.normal));
      query.scratch.touches.back().lifts = lip;

      return true;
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

      if (reportOntoFace(query, face, along, nearest.point, height))
      {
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
