#include "MeshFace.h"
#include "ManifoldInternal.h"
#include "MeshBody.h"
#include <objects/components/collisions/MeshFaces.h>
#include <objects/components/collisions/TriangleEdges.h>
#include <objects/components/collisions/TriangleMesh.h>
#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace collisions::detail {
  namespace {
    [[nodiscard]] glm::dvec3 placed(const MeshFrame& frame, const glm::vec3& point)
    {
      return glm::dvec3(frame.precise * glm::dvec4(point, 1.0));
    }

    [[nodiscard]] Edge edgeOf(const MeshFrame& frame, const MeshFaceEdge& stored, const glm::dvec3& a,
                              const glm::dvec3& b, const glm::vec3& normal)
    {
      Edge edge;
      if ((stored.flags & outerEdgeBit(0)) != 0)
      {
        edge.outer = true;
        return edge;
      }
      if ((stored.flags & convexEdgeBit(0)) == 0)
      {
        return edge;
      }

      // Scale changes how sharp a ridge is, so that is judged in the world.
      const glm::vec3 across(glm::cross(a - b, placed(frame, stored.opposite) - b));
      const float length = glm::length(across);
      const float cosine = length > 0.0f ? glm::dot(normal, across / length) : -1.0f;

      edge.outer = cosine < sameDirectionCosine;
      edge.fold = cosine;
      edge.spread = edge.outer ? 0.0f : std::sqrt(std::max(1.0f - cosine * cosine, 0.0f));

      return edge;
    }

    // One Sutherland-Hodgman pass over the loop, keeping what each edge allows. A cut runs within the face, so it
    // allows nothing.
    void cutBy(FaceBuffers& buffers, const int axis, const double limit, const double sign)
    {
      auto& loop = buffers.loop;
      auto& edges = buffers.edges;
      buffers.nextLoop.clear();
      buffers.nextEdges.clear();
      for (size_t i = 0; i < loop.size(); ++i)
      {
        const glm::dvec3& current = loop[i];
        const glm::dvec3& next = loop[(i + 1) % loop.size()];
        const double here = sign * (limit - current[axis]);
        const double there = sign * (limit - next[axis]);
        if (here >= 0.0)
        {
          buffers.nextLoop.push_back(current);
          buffers.nextEdges.push_back(edges[i]);
        }
        if ((here >= 0.0) != (there >= 0.0))
        {
          buffers.nextLoop.push_back(current + (next - current) * (here / (here - there)));
          buffers.nextEdges.push_back(here >= 0.0 ? Edge{} : edges[i]);
        }
      }
      loop.swap(buffers.nextLoop);
      edges.swap(buffers.nextEdges);
    }

    // The face's corners and edges in the world, and its normal. Empty when it has no area there.
    [[nodiscard]] std::optional<glm::vec3> placeFace(const MeshFrame& frame, const size_t index, FaceBuffers& buffers)
    {
      const auto corners = frame.mesh->faces().cornersOf(index);
      const auto edges = frame.mesh->faces().edgesOf(index);
      const size_t count = corners.size();

      // A mirrored mesh goes round the other way, which keeps the outside outside and renumbers the edges.
      buffers.loop.clear();
      for (size_t i = 0; i < count; ++i)
      {
        buffers.loop.push_back(placed(frame, corners[frame.mirrored ? count - 1 - i : i]));
      }

      glm::dvec3 area(0.0);
      for (size_t i = 2; i < count; ++i)
      {
        area += glm::cross(buffers.loop[i - 1] - buffers.loop[0], buffers.loop[i] - buffers.loop[0]);
      }
      const double length = glm::length(area);
      if (!(length > 0.0))
      {
        return std::nullopt;
      }
      const glm::vec3 normal(area / length);

      buffers.edges.clear();
      for (size_t i = 0; i < count; ++i)
      {
        const auto& stored = edges[frame.mirrored ? (2 * count - 2 - i) % count : i];
        buffers.edges.push_back(edgeOf(frame, stored, buffers.loop[i], buffers.loop[(i + 1) % count], normal));
      }

      return normal;
    }

    void cutToRegion(FaceBuffers& buffers, const Region& region)
    {
      glm::dvec3 low = buffers.loop.front();
      glm::dvec3 high = low;
      for (const auto& point : buffers.loop)
      {
        low = glm::min(low, point);
        high = glm::max(high, point);
      }
      for (int axis = 0; axis < 3 && !buffers.loop.empty(); ++axis)
      {
        if (high[axis] > region.high[axis])
        {
          cutBy(buffers, axis, region.high[axis], 1.0);
        }
        if (low[axis] < region.low[axis])
        {
          cutBy(buffers, axis, region.low[axis], -1.0);
        }
      }
    }

    // Whether every corner of the face furthest along direction is on the edge's line, and one of them ends the edge.
    [[nodiscard]] bool holdsFurthest(const Face& face, const size_t edge, const glm::vec3& direction, const float most)
    {
      const auto isFurthest = [&](const glm::vec3& corner)
      {
        return glm::dot(corner, direction) >= most - detail::dedupeDistance;
      };
      if (!isFurthest(face.corner(edge)) && !isFurthest(face.corner(edge + 1)))
      {
        return false;
      }

      const glm::vec3 outward = outwardOf(face, edge);

      return std::ranges::all_of(face.corners, [&](const glm::vec3& corner)
      {
        return !isFurthest(corner) || std::abs(glm::dot(outward, corner - face.corner(edge))) <=
                                        detail::dedupeDistance;
      });
    }
  }

  [[nodiscard]] std::optional<Face> faceOf(const MeshFrame& frame, const size_t index, const Region& region,
                                           FaceBuffers& buffers)
  {
    const auto normal = placeFace(frame, index, buffers);
    if (!normal)
    {
      return std::nullopt;
    }

    cutToRegion(buffers, region);
    if (buffers.loop.size() < 3)
    {
      return std::nullopt;
    }

    buffers.corners.assign(buffers.loop.begin(), buffers.loop.end());

    return Face{ buffers.corners, buffers.edges, *normal };
  }

  [[nodiscard]] glm::vec3 outwardOf(const Face& face, const size_t edge)
  {
    const glm::vec3 across = glm::cross(face.corner(edge + 1) - face.corner(edge), face.normal);
    const float length = glm::length(across);

    return length > 0.0f ? across / length : glm::vec3(0);
  }

  [[nodiscard]] bool isOver(const Face& face, const glm::vec3& point)
  {
    for (size_t edge = 0; edge < face.corners.size(); ++edge)
    {
      if (glm::dot(outwardOf(face, edge), point - face.corner(edge)) > detail::dedupeDistance)
      {
        return false;
      }
    }

    return true;
  }

  [[nodiscard]] bool hasOuterEdge(const Face& face)
  {
    return std::ranges::any_of(face.edges, &Edge::outer);
  }

  [[nodiscard]] bool allows(const Face& face, const size_t edge, const glm::vec3& direction)
  {
    const float lean = glm::dot(direction, outwardOf(face, edge));
    const float up = glm::dot(direction, face.normal);
    const float across = std::sqrt(lean * lean + up * up);
    const Edge& held = face.edges[edge];
    if (held.outer)
    {
      return !(lean > leanTolerance) || up >= std::max(held.fold, 0.0f) * across - leanTolerance;
    }

    return !(lean > held.spread * across + leanTolerance);
  }

  [[nodiscard]] float furthestAlong(const std::span<const glm::vec3> corners, const glm::vec3& direction)
  {
    float most = std::numeric_limits<float>::lowest();
    for (const auto& corner : corners)
    {
      most = std::max(most, glm::dot(corner, direction));
    }

    return most;
  }

  [[nodiscard]] bool isAllowed(const Face& face, const glm::vec3& direction)
  {
    if (glm::dot(direction, face.normal) < -leanTolerance)
    {
      return false;
    }

    const float most = furthestAlong(face.corners, direction);
    for (size_t edge = 0; edge < face.corners.size(); ++edge)
    {
      if (!allows(face, edge, direction) && holdsFurthest(face, edge, direction, most))
      {
        return false;
      }
    }

    return true;
  }

  [[nodiscard]] float depthAlong(const MeshBody& body, const std::span<const glm::vec3> corners,
                                 const glm::vec3& direction)
  {
    return furthestAlong(corners, direction) - glm::dot(body.surfacePoint(-direction), direction);
  }

  [[nodiscard]] std::optional<std::array<glm::vec3, 2>> leadingEdge(const Face& face, const glm::vec3& direction,
                                                                    const float tolerance)
  {
    const float most = furthestAlong(face.corners, direction);
    std::optional<glm::vec3> first;
    glm::vec3 second(0.0f);
    for (const auto& corner : face.corners)
    {
      if (glm::dot(corner, direction) < most - tolerance)
      {
        continue;
      }
      if (!first)
      {
        first = corner;
        second = corner;
      }
      second = glm::distance(corner, *first) > glm::distance(second, *first) ? corner : second;
    }

    const bool straight = std::ranges::all_of(face.corners, [&](const glm::vec3& corner)
    {
      return glm::dot(corner, direction) < most - tolerance ||
             glm::distance(corner, detail::closestPointOnSegment(corner, *first, second)) <= tolerance;
    });

    return straight ? std::optional(std::array{ *first, second }) : std::nullopt;
  }

  [[nodiscard]] bool isFlattened(const glm::mat4& matrix)
  {
    const glm::mat3 linear(matrix);
    const float size = glm::length(linear[0]) * glm::length(linear[1]) * glm::length(linear[2]);

    return !(std::abs(glm::determinant(linear)) > 1e-6f * size);
  }
}
