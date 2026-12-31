#include "MeshQueries.h"
#include <objects/components/collisions/StaticMeshCollider.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace {
  // Of the largest coordinate involved, to cover the rounding of a query taken into the mesh's space.
  constexpr float roundingPad = 1e-5f;

  using Corners = std::array<glm::vec3, 3>;

  // One collider's mesh with the map between its space and the world.
  struct Placed {
    const TriangleMesh& mesh;
    glm::mat4 world;
    // Absent under a scale that flattens the mesh, which leaves the tree no way in.
    std::optional<glm::mat3> inverse;
    bool mirrored;

    // In the world, turned so that the front is counter-clockwise there.
    [[nodiscard]] Corners corners(const uint32_t triangle) const
    {
      Corners result;
      for (int i = 0; i < 3; ++i)
      {
        const glm::vec3& local = mesh.positions()[mesh.indices()[3 * triangle + i]];
        result[i] = glm::vec3(world * glm::vec4(local, 1.0f));
      }
      if (mirrored)
      {
        std::swap(result[1], result[2]);
      }

      return result;
    }

    [[nodiscard]] glm::vec3 toLocal(const glm::vec3& point) const
    {
      return *inverse * (point - glm::vec3(world[3]));
    }

    [[nodiscard]] float pad(const glm::vec3& local) const
    {
      const TriangleBox box = mesh.tree().bounds();
      const glm::vec3 largest = glm::max(glm::abs(local), glm::max(glm::abs(box.min), glm::abs(box.max)));

      return roundingPad * std::max({ largest.x, largest.y, largest.z });
    }
  };

  [[nodiscard]] std::optional<Placed> place(StaticMeshCollider& collider)
  {
    const auto& mesh = collider.getMesh();
    if (!mesh || mesh->tree().empty())
    {
      return std::nullopt;
    }

    const glm::mat4& world = collider.getWorldMatrix();
    const glm::mat3 linear(world);
    const float determinant = glm::determinant(linear);
    Placed placed{ *mesh, world, std::nullopt, determinant < 0.0f };
    const glm::mat3 inverse = glm::inverse(linear);
    if (std::isfinite(glm::dot(inverse[0], inverse[0]) + glm::dot(inverse[1], inverse[1])
                      + glm::dot(inverse[2], inverse[2])))
    {
      placed.inverse = inverse;
    }

    return placed;
  }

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
        p[i] = { from[m_x] - m_shear.x * from[m_z], from[m_y] - m_shear.y * from[m_z], m_shear.z * from[m_z] };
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

    // Which side of the edge from a to b the ray passes; a tie in float is settled in double.
    [[nodiscard]] static float edge(const glm::vec3& a, const glm::vec3& b)
    {
      const float side = a.x * b.y - a.y * b.x;
      if (side != 0.0f)
      {
        return side;
      }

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
      placed.mesh.tree().forEachAlongRay(local, *placed.inverse * dir, maxDistance, placed.pad(local), meet);
      return;
    }

    for (uint32_t triangle = 0; triangle < placed.mesh.triangleCount(); ++triangle)
    {
      meet(triangle);
    }
  }

  // Ericson, Real-Time Collision Detection, 5.1.5. The triangle must have area.
  [[nodiscard]] glm::vec3 closestPoint(const glm::vec3& point, const Corners& corners)
  {
    const auto& [a, b, c] = corners;
    const glm::vec3 normal = glm::cross(b - a, c - a);
    bool within = true;
    for (int i = 0; i < 3; ++i)
    {
      const glm::vec3 side = corners[(i + 1) % 3] - corners[i];
      within = within && glm::dot(glm::cross(normal, side), point - corners[i]) >= 0.0f;
    }
    if (within && glm::dot(normal, normal) > 0.0f)
    {
      return point - normal * (glm::dot(point - a, normal) / glm::dot(normal, normal));
    }

    glm::vec3 best = a;
    float nearest = std::numeric_limits<float>::max();
    for (int i = 0; i < 3; ++i)
    {
      const glm::vec3 side = corners[(i + 1) % 3] - corners[i];
      const float length = glm::dot(side, side);
      const float along = length > 0.0f ? std::clamp(glm::dot(point - corners[i], side) / length, 0.0f, 1.0f) : 0.0f;
      const glm::vec3 candidate = corners[i] + side * along;
      if (const float distance = glm::dot(point - candidate, point - candidate); distance < nearest)
      {
        nearest = distance;
        best = candidate;
      }
    }

    return best;
  }
}

namespace meshQueries {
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
    // A tie goes to the lower triangle, however the tree orders them.
    const auto meet = [&](const uint32_t triangle)
    {
      if (const auto distance = ray.meet(placed->corners(triangle));
          distance && (*distance < nearest || (*distance == nearest && triangle < hit)))
      {
        nearest = *distance;
        hit = triangle;
      }

      return nearest;
    };

    alongRay(*placed, origin, dir, maxDistance, meet);
    if (hit == std::numeric_limits<uint32_t>::max())
    {
      return false;
    }

    const Corners corners = placed->corners(hit);
    t = nearest;
    normal = glm::normalize(glm::cross(corners[1] - corners[0], corners[2] - corners[0]));

    return true;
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
      const glm::vec3 away = center - closestPoint(center, placed->corners(triangle));

      return glm::dot(away, away) <= radius * radius;
    };

    if (!placed->inverse)
    {
      for (uint32_t triangle = 0; triangle < placed->mesh.triangleCount(); ++triangle)
      {
        if (reaches(triangle))
        {
          return true;
        }
      }

      return false;
    }

    // The box, in the mesh's space, around what the sphere becomes there.
    const glm::mat3 rows = glm::transpose(*placed->inverse);
    const glm::vec3 local = placed->toLocal(center);
    const glm::vec3 half = radius * glm::vec3(glm::length(rows[0]), glm::length(rows[1]), glm::length(rows[2]))
                           + placed->pad(local);

    return placed->mesh.tree().anyOverlapping({ local - half, local + half }, reaches);
  }
}
