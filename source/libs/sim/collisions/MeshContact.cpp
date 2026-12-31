#include "MeshContact.h"
#include "FaceManifold.h"
#include "ManifoldInternal.h"
#include "MeshBody.h"
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/TriangleEdges.h>
#include <objects/components/collisions/TriangleTree.h>
#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>

namespace collisions {
  namespace {
    using detail::Candidate;
    using detail::MeshBody;

    // Contacts and seams within 5 degrees of each other count as one direction.
    constexpr float sameDirectionCosine = 0.9961947f;
    constexpr float minimumContactDepth = 1e-6f;
    // How far a direction may lean over an edge, or a gap exceed the sweep, by rounding.
    constexpr float leanTolerance = 5e-3f;
    constexpr float depthTie = 1e-5f;

    // A triangle in the world, counter-clockwise about normal. Edge e runs from corner e to corner (e + 1) % 3.
    struct Face {
      std::array<glm::vec3, 3> corners;
      glm::vec3 normal;
      std::array<bool, 3> outer{};   // contacts may take their normal from this edge
      std::array<float, 3> fold{};   // for an outer edge, the cosine of the turn to the neighbor, -1 when open
      std::array<float, 3> spread{}; // for a convex edge that is not outer, the sine of its turn
    };

    // How far one triangle is into the body along the one direction it pushes, negative while apart, and the body's
    // points that meet it: count of them from first in the scratch points.
    struct Touch {
      glm::vec3 normal;
      float depth;
      size_t first;
      size_t count;
      std::array<glm::vec3, 3> corners; // of its triangle
      bool dropped = false;
    };

    // Kept by each thread so that a triangle costs no allocation.
    struct Scratch {
      std::vector<Touch> touches;
      std::vector<Candidate> points;
      std::vector<glm::vec3> polygon;
      std::vector<glm::vec3> clipped;
      std::vector<glm::vec3> axes;
    };

    struct Query {
      MeshBody& body;
      glm::vec3 sweep;
      float reach; // the longest way the body can come this tick, in any direction
      Scratch& scratch;
    };

    struct MeshFrame {
      const StaticMeshCollider* collider;
      const TriangleMesh* mesh;
      glm::mat4 matrix;
      bool mirrored;
    };

    void describeEdge(Face& face, const MeshFrame& frame, const size_t triangle, const size_t edge,
                      const size_t stored)
    {
      const uint8_t flags = frame.mesh->edgeFlags(triangle);
      face.fold[edge] = -1.0f;
      if ((flags & outerEdgeBit(static_cast<uint32_t>(stored))) != 0)
      {
        face.outer[edge] = true;
        return;
      }
      if ((flags & convexEdgeBit(static_cast<uint32_t>(stored))) == 0)
      {
        return;
      }

      // Scale changes how sharp a ridge is, so that is judged in the world.
      const auto opposite = frame.mesh->oppositeVertex(triangle, stored);
      const glm::vec3 far(frame.matrix * glm::vec4(frame.mesh->positions()[opposite], 1.0f));
      const glm::vec3& a = face.corners[edge];
      const glm::vec3& b = face.corners[(edge + 1) % 3];
      const glm::vec3 across = glm::cross(a - b, far - b);
      const float length = glm::length(across);
      const float cosine = length > 0.0f ? glm::dot(face.normal, across / length) : -1.0f;

      face.outer[edge] = cosine < sameDirectionCosine;
      face.fold[edge] = cosine;
      face.spread[edge] = face.outer[edge] ? 0.0f : std::sqrt(std::max(1.0f - cosine * cosine, 0.0f));
    }

    [[nodiscard]] std::optional<Face> faceOf(const MeshFrame& frame, const size_t triangle)
    {
      // A mirrored mesh swaps two corners, which keeps the outside outside, and so renumbers the edges.
      const std::array<size_t, 3> order = frame.mirrored ? std::array<size_t, 3>{ 0, 2, 1 }
                                                         : std::array<size_t, 3>{ 0, 1, 2 };
      const std::array<size_t, 3> stored = frame.mirrored ? std::array<size_t, 3>{ 2, 1, 0 }
                                                          : std::array<size_t, 3>{ 0, 1, 2 };
      Face face;
      for (size_t i = 0; i < 3; ++i)
      {
        const uint32_t vertex = frame.mesh->indices()[3 * triangle + order[i]];
        face.corners[i] = glm::vec3(frame.matrix * glm::vec4(frame.mesh->positions()[vertex], 1.0f));
      }

      const auto& [a, b, c] = face.corners;
      if (!hasArea(a, b, c))
      {
        return std::nullopt;
      }
      face.normal = glm::normalize(glm::cross(b - a, c - a));

      for (size_t edge = 0; edge < 3; ++edge)
      {
        describeEdge(face, frame, triangle, edge, stored[edge]);
      }

      return face;
    }

    // Away from the triangle in its plane, across the edge.
    [[nodiscard]] glm::vec3 outwardOf(const Face& face, const size_t edge)
    {
      return glm::normalize(glm::cross(face.corners[(edge + 1) % 3] - face.corners[edge], face.normal));
    }

    [[nodiscard]] bool isOver(const Face& face, const glm::vec3& point)
    {
      for (size_t edge = 0; edge < 3; ++edge)
      {
        if (glm::dot(outwardOf(face, edge), point - face.corners[edge]) > detail::dedupeDistance)
        {
          return false;
        }
      }

      return true;
    }

    [[nodiscard]] bool hasOuterEdge(const Face& face)
    {
      return face.outer[0] || face.outer[1] || face.outer[2];
    }

    // Whether the edge allows a direction that leans over it from the face: an outer one as far round as the
    // neighbor's face, an open one any way up, and an inner one not past the turn between the two faces.
    [[nodiscard]] bool allows(const Face& face, const size_t edge, const glm::vec3& direction)
    {
      const float lean = glm::dot(direction, outwardOf(face, edge));
      if (face.outer[edge])
      {
        return !(lean > leanTolerance) ||
               glm::dot(direction, face.normal) >= std::max(face.fold[edge], 0.0f) - leanTolerance;
      }

      return !(lean > face.spread[edge] + leanTolerance);
    }

    // The corners of the triangle furthest along direction, as bits.
    [[nodiscard]] uint32_t supportOf(const Face& face, const glm::vec3& direction)
    {
      const std::array<float, 3> along{ glm::dot(face.corners[0], direction), glm::dot(face.corners[1], direction),
                                        glm::dot(face.corners[2], direction) };
      const float most = std::max({ along[0], along[1], along[2] });

      uint32_t corners = 0;
      for (uint32_t i = 0; i < 3; ++i)
      {
        corners |= along[i] >= most - detail::dedupeDistance ? 1u << i : 0u;
      }

      return corners;
    }

    // A body may be pushed off along direction only if the edges that hold the triangle's furthest part allow it.
    [[nodiscard]] bool isAllowed(const Face& face, const glm::vec3& direction)
    {
      if (glm::dot(direction, face.normal) < -leanTolerance)
      {
        return false;
      }

      const uint32_t support = supportOf(face, direction);
      for (size_t edge = 0; edge < 3; ++edge)
      {
        const uint32_t ends = 1u << edge | 1u << (edge + 1) % 3;
        if ((support & ~ends) == 0 && !allows(face, edge, direction))
        {
          return false;
        }
      }

      return true;
    }

    // How far the body has to move along direction to be past all of the triangle.
    [[nodiscard]] float depthAlong(const MeshBody& body, const std::array<glm::vec3, 3>& corners,
                                   const glm::vec3& direction)
    {
      const float furthest = std::max({ glm::dot(corners[0], direction), glm::dot(corners[1], direction),
                                        glm::dot(corners[2], direction) });

      return furthest - glm::dot(body.surfacePoint(-direction), direction);
    }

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

      query.body.axes(face.corners, query.scratch.axes);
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

    // Whether the point lies on the edge's line.
    [[nodiscard]] bool isOnEdge(const Face& face, const size_t edge, const glm::vec3& point)
    {
      return std::abs(glm::dot(outwardOf(face, edge), point - face.corners[edge])) < 10.0f * detail::dedupeDistance;
    }

    // The direction a triangle pushes along toward its nearest point to the body. Empty when that is over an inner
    // edge the body is past, which is the neighbor's to answer.
    [[nodiscard]] std::optional<glm::vec3> limited(const Face& face, const detail::Nearest& nearest)
    {
      glm::vec3 direction = nearest.normal;
      for (size_t edge = 0; edge < 3; ++edge)
      {
        if (face.outer[edge] || !isOnEdge(face, edge, nearest.point))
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
      for (size_t edge = 0; edge < 3 && !polygon.empty(); ++edge)
      {
        clipBy(query.scratch, face.corners[edge], -outwardOf(face, edge));
      }

      for (const auto& point : polygon)
      {
        addPoint(query, touch, point, -glm::dot(point - face.corners[0], face.normal));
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

    // Where the triangle, or its edge that leads along the normal, runs across the body's facing side.
    void addEdgePoints(const Query& query, const Face& face, const Touch& touch)
    {
      const uint32_t support = supportOf(face, touch.normal);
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
      if (support == 3u || support == 5u || support == 6u)
      {
        polygon.assign({ face.corners[support == 6u ? 1 : 0], face.corners[support == 3u ? 1 : 2] });
      }
      clipToSide(query.scratch, feature, touch.normal);

      for (const auto& point : polygon)
      {
        const glm::vec3 on = point - touch.normal * (glm::dot(point - feature[0], across) / facing);
        addPoint(query, touch, on, glm::dot(point - on, touch.normal));
      }
    }

    // witness is a point of the body's surface to stand in when its sides give none, or lie less deep.
    [[nodiscard]] Touch touchOf(const Query& query, const Face& face, const glm::vec3& normal, const float depth,
                                const glm::vec3& witness)
    {
      auto& points = query.scratch.points;
      Touch touch{ normal, depth, points.size(), 0, face.corners };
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

    // The body overlaps the triangle.
    void collectOverlap(const Query& query, const Face& face)
    {
      const auto [normal, depth] = shortestWayOff(query, face);
      if (depth > 0.0f)
      {
        report(query, face, normal, depth, query.body.surfacePoint(-normal));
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
      query.body.axes(face.corners, axes);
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

    // The body's point that reaches the triangle when the two meet along axis.
    [[nodiscard]] glm::vec3 meetingPoint(const Query& query, const Face& face, const Parting& parting)
    {
      const glm::vec3 moved = query.sweep * std::min(parting.closes, 1.0f);
      const auto& feature = query.body.feature(parting.axis);
      const glm::vec3 middle = std::accumulate(feature.begin(), feature.end(), glm::vec3(0)) /
                               static_cast<float>(feature.size());

      std::array<glm::vec3, 3> ahead{};
      size_t count = 0;
      const float furthest = std::max({ glm::dot(face.corners[0], parting.axis),
                                        glm::dot(face.corners[1], parting.axis),
                                        glm::dot(face.corners[2], parting.axis) });
      for (const auto& corner : face.corners)
      {
        if (glm::dot(corner, parting.axis) >= furthest - 1e-3f)
        {
          ahead[count++] = corner;
        }
      }

      if (count == 3 || feature.size() == 1)
      {
        return middle;
      }

      // Where the triangle's part that leads is, brought back to the body as it is now and onto its side.
      glm::vec3 point = (count == 1 ? ahead[0] : detail::closestPointOnSegment(middle + moved, ahead[0], ahead[1])) -
                        moved;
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
      Touch touch{ face.normal, -height, points.size(), 0, face.corners };
      addFacePoints(query, face, touch);
      touch.count = points.size() - touch.first;
      if (touch.count == 0)
      {
        return;
      }

      touch.depth = std::ranges::max(points | std::views::drop(touch.first), {}, &Candidate::depth).depth;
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

      const Parting last = lastToClose(query, face, along, height);
      report(query, face, last.axis, -last.gap,
             last.axis == along.axis ? witness : meetingPoint(query, face, last));
    }

    // Whether the body's middle, now behind the face, got there through it this tick.
    [[nodiscard]] bool cameThrough(const Query& query, const Face& face)
    {
      const glm::vec3 from = query.body.center() - query.sweep;
      const float before = glm::dot(from - face.corners[0], face.normal);
      const float after = glm::dot(query.body.center() - face.corners[0], face.normal);

      return before > 0.0f && after <= 0.0f && isOver(face, from + query.sweep * (before / (before - after)));
    }

    // One triangle against the body, by themselves: its distance and direction, whatever the others are.
    void collectTriangle(const Query& query, const Face& face)
    {
      if (!(glm::dot(query.body.center() - face.corners[0], face.normal) > 0.0f) && !cameThrough(query, face))
      {
        return;
      }

      const glm::vec3 lowest = query.body.surfacePoint(-face.normal);
      const float height = glm::dot(lowest - face.corners[0], face.normal);
      if (!(height <= query.reach))
      {
        return;
      }

      // With a lowest point over the triangle the face's own plane is the nearest, whichever such point it is.
      if (isOver(face, lowest) && (height >= 0.0f || !hasOuterEdge(face)))
      {
        report(query, face, face.normal, -height, lowest);

        return;
      }

      const auto nearest = query.body.closest(face.corners);
      if (!nearest)
      {
        collectOverlap(query, face);
      }
      else if (nearest->distance <= query.reach)
      {
        reportApart(query, face, *nearest, height);
      }
    }

    // Whether the plane that other holds the body behind already keeps all of touch's triangle off it. One that pushes
    // the same way no deeper is not: it merges, and brings its points.
    [[nodiscard]] bool isImplied(const Query& query, const Touch& touch, const Touch& other)
    {
      const bool merges = glm::dot(other.normal, touch.normal) >= sameDirectionCosine &&
                          touch.depth <= other.depth + detail::dedupeDistance;

      return &other != &touch && !merges &&
             depthAlong(query.body, touch.corners, other.normal) <= other.depth + detail::dedupeDistance;
    }

    // One push for one overlap: drops each touch whose triangle another's plane already keeps off the body. Shallow
    // ones answer for deep ones first, as out through the near side of a solid. Then a deep one may answer for one
    // that leans off its triangle's face, as the last stretch of a rim does for the vertex before it.
    void dropImplied(const Query& query)
    {
      auto& touches = query.scratch.touches;
      std::ranges::sort(touches, [](const Touch& a, const Touch& b)
      {
        return std::make_tuple(a.depth, a.normal.x, a.normal.y, a.normal.z) <
               std::make_tuple(b.depth, b.normal.x, b.normal.y, b.normal.z);
      });

      size_t kept = 0;
      for (size_t i = 0; i < touches.size(); ++i)
      {
        const auto end = touches.begin() + static_cast<std::ptrdiff_t>(kept);
        if (std::none_of(touches.begin(), end,
                         [&](const Touch& other) { return isImplied(query, touches[i], other); }))
        {
          touches[kept++] = touches[i];
        }
      }
      touches.resize(kept);

      for (auto& touch : touches)
      {
        const bool leans = touch.normal != glm::normalize(glm::cross(touch.corners[1] - touch.corners[0],
                                                                      touch.corners[2] - touch.corners[0]));
        touch.dropped = leans && std::ranges::any_of(touches, [&](const Touch& other)
        {
          return !other.dropped && isImplied(query, touch, other);
        });
      }
      std::erase_if(touches, [](const Touch& touch) { return touch.dropped; });
    }

    // How far the touch's direction has to push to keep the body out over the tick.
    [[nodiscard]] float needOf(const float depth, const glm::vec3& normal, const glm::vec3& sweep)
    {
      return depth + std::max(glm::dot(sweep, -normal), 0.0f);
    }

    // A gap longer than the tick's move cannot be closed, whatever turns the body. The nearest one within the margin
    // stays, for a body that is at rest.
    void dropUnreachable(const Query& query)
    {
      auto& touches = query.scratch.touches;
      float nearest = std::numeric_limits<float>::lowest();
      for (const auto& touch : touches)
      {
        nearest = std::max(nearest, touch.depth);
      }

      const float longest = glm::length(query.sweep) + leanTolerance;
      std::erase_if(touches, [&](const Touch& touch)
      {
        const bool resting = touch.depth >= nearest &&
                             needOf(touch.depth, touch.normal, query.sweep) > -contactMargin;

        return !(-touch.depth <= longest) && !resting;
      });
    }

    // Whether the matrix squashes the mesh to a plane or less, whatever its size.
    [[nodiscard]] bool isFlattened(const glm::mat4& matrix)
    {
      const glm::mat3 linear(matrix);
      const float size = glm::length(linear[0]) * glm::length(linear[1]) * glm::length(linear[2]);

      return !(std::abs(glm::determinant(linear)) > 1e-6f * size);
    }

    [[nodiscard]] TriangleBox localQueryBox(Collider& collider, const glm::vec3& sweep, const glm::mat4& toLocal)
    {
      const auto& box = collider.getBoundingBox();
      const glm::vec3 low = glm::vec3(box.minX, box.minY, box.minZ) + glm::min(sweep, glm::vec3(0)) - contactMargin;
      const glm::vec3 high = glm::vec3(box.maxX, box.maxY, box.maxZ) + glm::max(sweep, glm::vec3(0)) + contactMargin;

      TriangleBox local;
      for (int i = 0; i < 8; ++i)
      {
        const glm::vec3 corner((i & 1) ? high.x : low.x, (i & 2) ? high.y : low.y, (i & 4) ? high.z : low.z);
        local.add(glm::vec3(toLocal * glm::vec4(corner, 1.0f)));
      }

      return local;
    }

    [[nodiscard]] TriangleBox localQueryBox(Collider& collider, const float reach, const glm::mat4& toLocal)
    {
      const auto& box = collider.getBoundingBox();
      const glm::vec3 low = glm::vec3(box.minX, box.minY, box.minZ) - reach;
      const glm::vec3 high = glm::vec3(box.maxX, box.maxY, box.maxZ) + reach;

      TriangleBox local;
      for (int i = 0; i < 8; ++i)
      {
        const glm::vec3 corner((i & 1) ? high.x : low.x, (i & 2) ? high.y : low.y, (i & 4) ? high.z : low.z);
        local.add(glm::vec3(toLocal * glm::vec4(corner, 1.0f)));
      }

      return local;
    }

    // Every triangle's touch within reach, in this thread's scratch, which the next call reuses.
    [[nodiscard]] Scratch& touchesOf(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep)
    {
      static thread_local Scratch scratch;
      scratch.touches.clear();
      scratch.points.clear();

      const auto geometry = mesh.getMesh();
      auto body = MeshBody::of(collider);
      if (!geometry || !body)
      {
        return scratch;
      }

      const glm::mat4& matrix = mesh.getPlacedMatrix();
      if (isFlattened(matrix))
      {
        return scratch;
      }

      const MeshFrame frame{ &mesh, geometry.get(), matrix, glm::determinant(glm::mat3(matrix)) < 0.0f };
      const Query query{ *body, sweep, glm::length(sweep) + contactMargin, scratch };
      geometry->tree().forEachOverlapping(localQueryBox(collider, query.reach, glm::inverse(matrix)),
                                          [&](const uint32_t triangle)
      {
        if (const auto face = faceOf(frame, triangle))
        {
          collectTriangle(query, *face);
        }
      });
      dropImplied(query);
      dropUnreachable(query);

      return scratch;
    }

    // Body surface points pressing along one direction, with how far each is past the mesh now.
    struct Group {
      glm::vec3 normal;
      float deepest;
      std::vector<Candidate> points;
    };

    // Clipping a two-point feature goes out and back, and neighbors meet on a seam, so a point can arrive twice.
    void add(Group& group, const Candidate& candidate)
    {
      const auto known = std::ranges::find_if(group.points, [&candidate](const Candidate& kept)
      {
        return glm::distance(kept.point, candidate.point) < detail::dedupeDistance;
      });
      if (known == group.points.end())
      {
        group.points.push_back(candidate);
      }
      else
      {
        known->depth = std::max(known->depth, candidate.depth);
      }
    }

    // One point can be the furthest by two of corners' measures.
    [[nodiscard]] std::vector<Candidate> distinctOf(const std::vector<Candidate>& points)
    {
      Group group{};
      for (const auto& candidate : points)
      {
        add(group, candidate);
      }

      return group.points;
    }

    // A line lying along the mesh is cut at each triangle it crosses; only its ends help hold it. A line standing
    // further off at one end keeps its cuts, which are where a fast body is caught first.
    [[nodiscard]] std::optional<std::array<Candidate, 2>> endsOfLine(const std::vector<Candidate>& points)
    {
      if (points.size() < 3)
      {
        return std::nullopt;
      }
      const auto furthestFrom = [&points](const glm::vec3& from)
      {
        return *std::ranges::max_element(points, {}, [&from](const Candidate& c)
        {
          return glm::distance(c.point, from);
        });
      };
      const Candidate first = furthestFrom(points.front().point);
      const Candidate second = furthestFrom(first.point);
      const glm::vec3 along = glm::normalize(second.point - first.point);
      const float depths = (second.depth - first.depth) / glm::distance(first.point, second.point);
      const bool straight = std::abs(second.depth - first.depth) < contactMargin
        && std::ranges::all_of(points, [&](const Candidate& c)
      {
        const float at = glm::dot(c.point - first.point, along);

        return glm::distance(c.point, first.point + along * at) < detail::dedupeDistance &&
               c.depth < first.depth + depths * at + detail::dedupeDistance;
      });

      return straight ? std::optional(std::array{ first, second }) : std::nullopt;
    }

    // At most four of the points: the far ends of the patch and the widest on each side between them, which span a
    // face's corners, with the deepest in place of the one nearest it.
    [[nodiscard]] std::vector<Candidate> corners(const Group& group)
    {
      const auto& points = group.points;
      if (const auto ends = endsOfLine(points))
      {
        return { ends->begin(), ends->end() };
      }
      if (points.size() <= 4)
      {
        return points;
      }

      const auto furthest = [&points](const auto& measure)
      {
        return *std::ranges::max_element(points, {}, measure);
      };

      glm::vec3 middle(0);
      for (const auto& candidate : points)
      {
        middle += candidate.point / static_cast<float>(points.size());
      }

      const Candidate first = furthest([&](const Candidate& c) { return glm::distance(c.point, middle); });
      const Candidate second = furthest([&](const Candidate& c) { return glm::distance(c.point, first.point); });
      const glm::vec3 side = glm::cross(group.normal, second.point - first.point);
      std::vector<Candidate> chosen{ first, second,
                                     furthest([&](const Candidate& c) { return glm::dot(side, c.point); }),
                                     furthest([&](const Candidate& c) { return -glm::dot(side, c.point); }) };

      const Candidate deepest = furthest([](const Candidate& c) { return c.depth; });
      const auto nearest = std::ranges::min_element(chosen, {}, [&deepest](const Candidate& c)
      {
        return glm::distance(c.point, deepest.point);
      });
      if (deepest.depth > nearest->depth + detail::dedupeDistance)
      {
        *nearest = deepest;
      }

      return distinctOf(chosen);
    }

    [[nodiscard]] Contact makeContact(const Group& group, const glm::vec3& sweep)
    {
      const std::vector<Candidate> points = corners(group);

      float advance = std::max(glm::dot(sweep, -group.normal), 0.0f);
      if (!(group.deepest + advance > minimumContactDepth))
      {
        advance = minimumContactDepth - group.deepest;
      }

      Contact contact{ group.normal * (group.deepest + advance), points.front().point };
      contact.advance = advance;
      if (points.size() < 2)
      {
        return contact;
      }

      contact.pointCount = static_cast<std::uint8_t>(points.size());
      for (size_t i = 0; i < points.size(); ++i)
      {
        contact.points[i] = points[i].point;
        contact.depths[i] = points[i].depth;
      }

      return contact;
    }

    // Deepest first picks which are kept, but depths trade places from tick to tick, and the solver warm starts a
    // contact by its place. Directions this far apart keep theirs.
    void sortByDirection(std::vector<Group>& groups)
    {
      std::ranges::sort(groups, {}, [](const Group& group)
      {
        return glm::dot(group.normal, glm::vec3(0.771f, 0.514f, 0.376f));
      });
    }

    // The touches the sweep goes furthest into first, and by direction and place among equals, so the order does not
    // follow the tree's.
    void sortByNeed(Scratch& scratch, const glm::vec3& sweep)
    {
      std::ranges::sort(scratch.touches, [&](const Touch& a, const Touch& b)
      {
        const auto key = [&](const Touch& touch)
        {
          const glm::vec3 point = touch.count > 0 ? scratch.points[touch.first].point : glm::vec3(0);

          return std::make_tuple(-needOf(touch.depth, touch.normal, sweep), touch.normal.x, touch.normal.y,
                                 touch.normal.z, point.x, point.y, point.z);
        };

        return key(a) < key(b);
      });
    }

    // One group for each direction, at most maxMeshManifolds, each as deep as its deepest touch. A sphere has one
    // surface point along a direction, so a group of it keeps the first alone.
    [[nodiscard]] std::vector<Group> groupsOf(Scratch& scratch, const glm::vec3& sweep, const bool onePoint)
    {
      sortByNeed(scratch, sweep);

      std::vector<Group> groups;
      for (const auto& touch : scratch.touches)
      {
        auto same = std::ranges::find_if(groups, [&touch](const Group& group)
        {
          return glm::dot(touch.normal, group.normal) >= sameDirectionCosine;
        });
        if (same == groups.end())
        {
          if (groups.size() == maxMeshManifolds)
          {
            continue;
          }
          groups.push_back({ touch.normal, touch.depth, {} });
          same = groups.end() - 1;
        }
        else if (onePoint)
        {
          continue;
        }

        same->deepest = std::max(same->deepest, touch.depth);
        for (size_t i = touch.first; i < touch.first + touch.count; ++i)
        {
          add(*same, scratch.points[i]);
        }
      }
      sortByDirection(groups);

      return groups;
    }

    [[nodiscard]] std::vector<Contact> contactsOf(Scratch& scratch, const glm::vec3& sweep, Collider& collider)
    {
      std::vector<Contact> contacts;
      for (const auto& group : groupsOf(scratch, sweep, collider.getColliderType() == ColliderType::sphereCollider))
      {
        contacts.push_back(makeContact(group, sweep));
      }

      return contacts;
    }

    [[nodiscard]] bool isTouching(const Scratch& scratch)
    {
      return std::ranges::any_of(scratch.touches, [](const Touch& touch)
      {
        return touch.depth > 0.0f;
      });
    }
  }

  std::vector<Contact> findMeshContacts(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep)
  {
    return contactsOf(touchesOf(collider, mesh, sweep), sweep, collider);
  }

  bool intersectsMesh(Collider& collider, StaticMeshCollider& mesh)
  {
    return isTouching(touchesOf(collider, mesh, glm::vec3(0)));
  }

  std::optional<float> distanceToMesh(StaticMeshCollider& mesh, const glm::vec3& point, const glm::vec3& direction)
  {
    const auto geometry = mesh.getMesh();
    const glm::mat4 matrix = geometry ? mesh.getPlacedMatrix() : glm::mat4(0.0f);
    if (isFlattened(matrix))
    {
      return std::nullopt;
    }

    constexpr float reach = 4.0f;
    const glm::mat4 toLocal = glm::inverse(matrix);
    TriangleBox box;
    box.add(glm::vec3(toLocal * glm::vec4(point - direction * reach, 1.0f)));
    box.add(glm::vec3(toLocal * glm::vec4(point + direction * reach, 1.0f)));

    const MeshFrame frame{ &mesh, geometry.get(), matrix, glm::determinant(glm::mat3(matrix)) < 0.0f };
    std::optional<float> nearest;
    geometry->tree().forEachOverlapping(box, [&](const uint32_t triangle)
    {
      const auto face = faceOf(frame, triangle);
      const float facing = face ? glm::dot(direction, face->normal) : 0.0f;
      if (!(facing < 0.0f))
      {
        return;
      }

      const float distance = glm::dot(face->corners[0] - point, face->normal) / facing;
      if (std::abs(distance) <= std::abs(nearest.value_or(reach)) && isOver(*face, point + direction * distance))
      {
        nearest = distance;
      }
    });

    return nearest;
  }

  MeshProbe probeMesh(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep)
  {
    Scratch& scratch = touchesOf(collider, mesh, sweep);
    const bool touching = isTouching(scratch);

    return { touching, contactsOf(scratch, sweep, collider) };
  }
}
