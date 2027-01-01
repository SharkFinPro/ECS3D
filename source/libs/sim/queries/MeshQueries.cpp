#include "MeshQueries.h"
#include "PlacedMesh.h"
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/TriangleEdges.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace {
  using namespace meshQueries::detail;

  // Woop, Benthin and Wald's watertight test: each edge is judged alike from both of its triangles, so a ray along
  // an edge or through a vertex cannot slip between them. Front faces only.
  class Ray {
  public:
    Ray(const glm::vec3& origin, const glm::vec3& dir)
      : m_origin(origin)
    {
      m_z = std::abs(dir.x) > std::abs(dir.y) ? 0 : 1;
      m_z = std::abs(dir[m_z]) > std::abs(dir.z) ? m_z : 2;
      m_x = (m_z + 1) % 3;
      m_y = (m_x + 1) % 3;
      if (dir[m_z] < 0.0f)
      {
        std::swap(m_x, m_y);
      }
      m_shear = { dir[m_x] / dir[m_z], dir[m_y] / dir[m_z], 1.0f / dir[m_z] };
    }

    // How far along the ray it meets the triangle, when it does.
    [[nodiscard]] std::optional<float> meet(const Corners& corners) const
    {
      std::array<glm::vec3, 3> p;
      for (int i = 0; i < 3; ++i)
      {
        const glm::vec3 from = corners[i] - m_origin;
        // The products are exact in double, which leaves no fusing to differ between a vertex's two triangles.
        const auto sheared = [&](const int axis, const float shear)
        {
          return static_cast<float>(static_cast<double>(from[axis])
                                    - static_cast<double>(shear) * static_cast<double>(from[m_z]));
        };
        p[i] = { sheared(m_x, m_shear.x), sheared(m_y, m_shear.y), m_shear.z * from[m_z] };
      }

      const float u = edge(p[2], p[1]);
      const float v = edge(p[0], p[2]);
      const float w = edge(p[1], p[0]);
      const float determinant = u + v + w;
      // Written so that NaN misses.
      if (!(u >= 0.0f && v >= 0.0f && w >= 0.0f && determinant > 0.0f))
      {
        return std::nullopt;
      }

      const float t = (u * p[0].z + v * p[1].z + w * p[2].z) / determinant;

      return t >= 0.0f ? std::optional(t) : std::nullopt;
    }

  private:
    glm::vec3 m_origin;
    glm::vec3 m_shear{ 0 };
    int m_x = 0;
    int m_y = 1;
    int m_z = 2;

    // Which side of the edge from a to b the ray passes. In double, where the products are exact: a fused float
    // a.x * b.y - a.y * b.x is not the negation of the same edge taken from b to a.
    [[nodiscard]] static float edge(const glm::vec3& a, const glm::vec3& b)
    {
      return static_cast<float>(static_cast<double>(a.x) * static_cast<double>(b.y)
                                - static_cast<double>(a.y) * static_cast<double>(b.x));
    }
  };

  // Visits every triangle the ray may meet within maxDistance; meet returns the limit from then on.
  template <typename Meet>
  void alongRay(const Placed& placed, const glm::vec3& origin, const glm::vec3& dir, const float maxDistance,
                const Meet& meet)
  {
    if (placed.inverse)
    {
      // The direction is not made unit again, so a distance along it is the world's.
      const glm::vec3 local = placed.toLocal(origin);
      placed.mesh.tree().forEachAlongRay(local, *placed.inverse * dir, maxDistance, placed.pad(origin), meet);
      return;
    }

    anyTriangle(placed, [&](const uint32_t triangle)
    {
      meet(triangle);
      return false;
    });
  }

}

namespace meshQueries {
  using namespace detail;

  bool rayMesh(StaticMeshCollider& collider, const glm::vec3& origin, const glm::vec3& dir, const float maxDistance,
               float& t, glm::vec3& normal)
  {
    const auto placed = place(collider);
    if (!placed)
    {
      return false;
    }

    const Ray ray(origin, dir);
    float nearest = maxDistance;
    uint32_t hit = std::numeric_limits<uint32_t>::max();
    glm::vec3 face{ 0 };
    // A tie goes to the lower triangle, however the tree orders them.
    const auto meet = [&](const uint32_t triangle)
    {
      const Corners corners = placed->corners(triangle);
      const auto distance = ray.meet(corners);
      if (!distance || !(*distance < nearest || (*distance == nearest && triangle < hit)))
      {
        return nearest;
      }
      if (const auto front = faceNormal(corners, !placed->inverse))
      {
        nearest = *distance;
        hit = triangle;
        face = *front;
      }

      return nearest;
    };

    alongRay(*placed, origin, dir, maxDistance, meet);
    if (hit == std::numeric_limits<uint32_t>::max())
    {
      return false;
    }

    t = nearest;
    normal = face;

    return true;
  }

  // Ericson, Real-Time Collision Detection, 5.1.5. In double: a thin triangle's normal in float is rounding noise.
  glm::dvec3 closestPoint(const glm::vec3& point, const std::array<glm::vec3, 3>& corners)
  {
    const glm::dvec3 p(point);
    const std::array<glm::dvec3, 3> v{ glm::dvec3(corners[0]), glm::dvec3(corners[1]), glm::dvec3(corners[2]) };
    const glm::dvec3 normal = glm::cross(v[1] - v[0], v[2] - v[0]);
    bool within = glm::dot(normal, normal) > 0.0;
    for (int i = 0; i < 3; ++i)
    {
      within = within && glm::dot(glm::cross(normal, v[(i + 1) % 3] - v[i]), p - v[i]) >= 0.0;
    }
    if (within)
    {
      return p - normal * (glm::dot(p - v[0], normal) / glm::dot(normal, normal));
    }

    glm::dvec3 best = v[0];
    double nearest = std::numeric_limits<double>::max();
    for (int i = 0; i < 3; ++i)
    {
      const glm::dvec3 side = v[(i + 1) % 3] - v[i];
      const double length = glm::dot(side, side);
      const double along = length > 0.0 ? std::clamp(glm::dot(p - v[i], side) / length, 0.0, 1.0) : 0.0;
      const glm::dvec3 candidate = v[i] + side * along;
      if (const double distance = glm::dot(p - candidate, p - candidate); distance < nearest)
      {
        nearest = distance;
        best = candidate;
      }
    }

    return best;
  }

  bool sphereOverlapsMesh(StaticMeshCollider& collider, const glm::vec3& center, const float radius)
  {
    const auto placed = place(collider);
    if (!placed)
    {
      return false;
    }

    const auto reaches = [&](const uint32_t triangle)
    {
      const glm::dvec3 away = glm::dvec3(center) - closestPoint(center, placed->corners(triangle));

      return glm::dot(away, away) <= static_cast<double>(radius) * static_cast<double>(radius);
    };

    if (!placed->inverse)
    {
      return anyTriangle(*placed, reaches);
    }

    // The box, in the mesh's space, around what the sphere becomes there.
    const glm::mat3 rows = glm::transpose(*placed->inverse);
    const glm::vec3 local = placed->toLocal(center);
    const glm::vec3 half = radius * glm::vec3(glm::length(rows[0]), glm::length(rows[1]), glm::length(rows[2]))
                           + placed->pad(center);

    return placed->mesh.tree().anyOverlapping({ local - half, local + half }, reaches);
  }
}
