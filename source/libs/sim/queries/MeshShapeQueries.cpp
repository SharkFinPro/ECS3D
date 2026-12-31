#include "MeshShapeQueries.h"
#include "MeshQueries.h"
#include "PlacedMesh.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

namespace {
  using namespace meshQueries;
  using namespace meshQueries::detail;

  // Relative to the sizes involved, so that rounding cannot open a gap between a box and a triangle.
  constexpr double satSlack = 1e-7;

  // A triangle's corners as seen from the shape's center.
  using Triangle = std::array<glm::dvec3, 3>;

  [[nodiscard]] Triangle relativeTo(const Corners& corners, const glm::vec3& center)
  {
    const glm::dvec3 origin(center);

    return { glm::dvec3(corners[0]) - origin, glm::dvec3(corners[1]) - origin, glm::dvec3(corners[2]) - origin };
  }

  [[nodiscard]] glm::vec3 halfOf(const Shape& shape)
  {
    if (!shape.box)
    {
      return glm::abs(shape.spine) + shape.radius;
    }

    glm::vec3 half(0);
    for (int i = 0; i < 3; ++i)
    {
      half += glm::abs(shape.axes[i]) * shape.halfExtents[i];
    }

    return half;
  }

  // The point of the triangle nearest to the capsule's core, or the sphere's center, carried to at. The distance to a
  // triangle is convex along the core, so it can be narrowed down.
  [[nodiscard]] std::pair<glm::dvec3, double> nearestToCore(const Shape& shape, const Triangle& triangle,
                                                            const glm::dvec3& at)
  {
    const Corners corners{ glm::vec3(triangle[0]), glm::vec3(triangle[1]), glm::vec3(triangle[2]) };
    const glm::dvec3 spine(shape.spine);
    const auto reach = [&](const double along)
    {
      const glm::dvec3 from = at + spine * along;
      const glm::dvec3 point = closestPoint(glm::vec3(from), corners);

      return std::pair{ point, glm::distance(point, from) };
    };

    double low = -1.0;
    double high = shape.spine == glm::vec3(0) ? -1.0 : 1.0;
    for (int i = 0; i < 48 && low < high; ++i)
    {
      const double third = (high - low) / 3.0;
      if (reach(low + third).second <= reach(high - third).second)
      {
        high -= third;
      }
      else
      {
        low += third;
      }
    }

    // The ends stay exact when the nearest is one of them, as for a capsule standing on a triangle.
    const auto first = reach(low);
    const auto last = reach(high);

    return first.second <= last.second ? first : last;
  }

  // Whether the box and the triangle are apart, by the separating axes.
  struct Separation {
    bool apart = false;

    void along(const Shape& shape, const Triangle& triangle, glm::dvec3 axis)
    {
      const double length = glm::length(axis);
      if (apart || !(length > 1e-9))
      {
        return;
      }
      axis /= length;

      double half = 0.0;
      for (int i = 0; i < 3; ++i)
      {
        half += std::abs(glm::dot(axis, glm::dvec3(shape.axes[i]))) * shape.halfExtents[i];
      }
      const glm::dvec3 on(glm::dot(axis, triangle[0]), glm::dot(axis, triangle[1]), glm::dot(axis, triangle[2]));
      const double low = std::min({ on.x, on.y, on.z });
      const double high = std::max({ on.x, on.y, on.z });
      // Each end has its own slack, so that triangles sharing an edge agree on it however far their other corners.
      apart = low - half - satSlack * (half + std::abs(low)) > 0.0 ||
              high + half + satSlack * (half + std::abs(high)) < 0.0;
    }
  };

  [[nodiscard]] bool isBoxApart(const Shape& shape, const Triangle& triangle)
  {
    Separation separation;
    const std::array sides{ triangle[1] - triangle[0], triangle[2] - triangle[1], triangle[0] - triangle[2] };
    separation.along(shape, triangle, glm::cross(sides[0], sides[1]));
    for (const auto& axis : shape.axes)
    {
      separation.along(shape, triangle, glm::dvec3(axis));
      for (const auto& side : sides)
      {
        separation.along(shape, triangle, glm::cross(glm::dvec3(axis), side));
      }
    }

    return separation.apart;
  }

  // The box, in the mesh's space, that holds what a world box of these half extents becomes there.
  [[nodiscard]] glm::vec3 localHalf(const Placed& placed, const glm::vec3& half, const glm::vec3& center)
  {
    return magnitudes(*placed.inverse) * half + placed.pad(center);
  }
}

namespace meshQueries {
  bool shapeOverlapsMesh(StaticMeshCollider& collider, const Shape& shape)
  {
    const auto placed = place(collider);
    if (!placed)
    {
      return false;
    }

    const auto touches = [&](const uint32_t index)
    {
      const Triangle triangle = relativeTo(placed->corners(index), shape.center);
      if (shape.box)
      {
        return !isBoxApart(shape, triangle);
      }

      // Most candidates are settled by the center alone, without the search along the core.
      const Corners corners{ glm::vec3(triangle[0]), glm::vec3(triangle[1]), glm::vec3(triangle[2]) };
      const double fromCenter = glm::length(closestPoint(glm::vec3(0), corners));
      const double radius = shape.radius;

      return fromCenter <= radius || (fromCenter <= radius + glm::length(shape.spine) &&
                                      nearestToCore(shape, triangle, glm::dvec3(0)).second <= radius);
    };

    if (!placed->inverse)
    {
      return anyTriangle(*placed, touches);
    }

    const glm::vec3 local = placed->toLocal(shape.center);
    const glm::vec3 half = localHalf(*placed, halfOf(shape), shape.center);

    return placed->mesh.tree().anyOverlapping({ local - half, local + half }, touches);
  }
}
