#include "MeshOracleShapes.h"

#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexMeshCollider.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <cstddef>

namespace meshOracle {
  namespace {
    // Points over a triangle, close enough together to find where the ground pokes into it.
    void sampleTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, std::vector<glm::vec3>& points)
    {
      const float longest = std::max({ glm::length(b - a), glm::length(c - a), glm::length(c - b) });
      const int cuts = static_cast<int>(longest / 0.05f) + 1;
      for (int i = 0; i <= cuts; ++i)
      {
        for (int j = 0; i + j <= cuts; ++j)
        {
          points.push_back(a + (b - a) * (static_cast<float>(i) / static_cast<float>(cuts)) +
                           (c - a) * (static_cast<float>(j) / static_cast<float>(cuts)));
        }
      }
    }

    // The faces of a box or hull, about the body's middle and not yet turned.
    std::vector<glm::vec3> faceSamples(Collider& body, const Kind kind)
    {
      std::vector<glm::vec3> points;
      if (kind == Kind::hull)
      {
        const auto& hull = static_cast<ConvexMeshCollider&>(body).getHull();
        for (size_t i = 0; i < hull.indices.size(); i += 3)
        {
          sampleTriangle(hull.vertices[hull.indices[i]] * 0.4f, hull.vertices[hull.indices[i + 1]] * 0.4f,
                         hull.vertices[hull.indices[i + 2]] * 0.4f, points);
        }

        return points;
      }

      const glm::vec3 h = body.getScale();
      for (int axis = 0; axis < 3; ++axis)
      {
        for (const float side : { -1.0f, 1.0f })
        {
          glm::vec3 o(0);
          glm::vec3 u(0);
          glm::vec3 v(0);
          o[axis] = side * h[axis];
          u[(axis + 1) % 3] = h[(axis + 1) % 3];
          v[(axis + 2) % 3] = h[(axis + 2) % 3];
          sampleTriangle(o - u - v, o + u - v, o + u + v, points);
          sampleTriangle(o - u - v, o + u + v, o - u + v, points);
        }
      }

      return points;
    }

    // The caps and side of a cylinder, where support points alone leave the flats bare.
    void sampleCylinder(const float radius, const float half, std::vector<glm::vec3>& points)
    {
      for (int i = 0; i < 96; ++i)
      {
        const float angle = static_cast<float>(i) * 0.06544985f;
        const glm::vec3 out(std::cos(angle), 0, std::sin(angle));
        for (int k = 0; k <= 16; ++k)
        {
          points.push_back(out * radius * (static_cast<float>(k) / 16.0f) + glm::vec3(0, half, 0));
          points.push_back(out * radius * (static_cast<float>(k) / 16.0f) - glm::vec3(0, half, 0));
          points.push_back(out * radius + glm::vec3(0, half * (static_cast<float>(k) / 8.0f - 1.0f), 0));
        }
      }
    }

    std::vector<glm::vec3> flatSamples(Collider& body, const Kind kind)
    {
      std::vector<glm::vec3> points;
      if (kind == Kind::box || kind == Kind::plank || kind == Kind::hull)
      {
        points = faceSamples(body, kind);
      }
      else if (kind == Kind::cylinder || kind == Kind::disc)
      {
        sampleCylinder(kind == Kind::disc ? 0.9f : 0.4f, kind == Kind::disc ? 0.05f : 0.4f, points);
      }

      return points;
    }

    std::vector<glm::vec3> surfaceOf(Collider& body, const Kind kind)
    {
      const auto center = body.getPosition();
      const auto turn = transformOf(body)->getOrientation();
      const bool faceted = kind == Kind::box || kind == Kind::plank || kind == Kind::hull;
      const std::vector<glm::vec3> local = flatSamples(body, kind);

      std::vector<glm::vec3> points;
      for (const auto& point : local)
      {
        points.push_back(center + turn * point);
      }
      for (int i = 0; !faceted && i < 3000; ++i)
      {
        const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / 3000.0f;
        const float ring = std::sqrt(1.0f - y * y);
        const float angle = 2.3999632f * static_cast<float>(i);
        points.push_back(body.findFurthestPoint(turn * glm::vec3(std::cos(angle) * ring, y, std::sin(angle) * ring)));
      }

      return points;
    }

    float insideHull(const ConvexHull& hull, const glm::vec3& q)
    {
      float inside = 1000.0f;
      for (size_t i = 0; i < hull.indices.size(); i += 3)
      {
        const glm::vec3 a = hull.vertices[hull.indices[i]] * 0.4f;
        const glm::vec3 n = glm::normalize(glm::cross(hull.vertices[hull.indices[i + 1]] * 0.4f - a,
                                                      hull.vertices[hull.indices[i + 2]] * 0.4f - a));
        inside = std::min(inside, glm::dot(n, a - q));
      }

      return inside;
    }

    // How far inside the body the point is: zero on its surface, negative outside. Capsules are judged apart.
    float insideBy(Collider& body, const Kind kind, const glm::vec3& point)
    {
      const auto turn = transformOf(body)->getOrientation();
      const glm::vec3 q = glm::inverse(turn) * (point - body.getPosition());
      if (kind == Kind::sphere)
      {
        return sphereRadius - glm::length(q);
      }
      if (kind == Kind::box || kind == Kind::plank)
      {
        const glm::vec3 inside = body.getScale() - glm::abs(q);

        return std::min({ inside.x, inside.y, inside.z });
      }
      if (kind == Kind::hull)
      {
        return insideHull(static_cast<ConvexMeshCollider&>(body).getHull(), q);
      }
      const float radius = kind == Kind::disc ? 0.9f : 0.4f;
      const float half = kind == Kind::disc ? 0.05f : 0.4f;

      return std::min(half - std::abs(q.y), radius - std::hypot(q.x, q.z));
    }
  }

  Ground::Ground(Random& random, const float bump)
  {
    for (int i = 0; i < (cells + 1) * (cells + 1); ++i)
    {
      heights.push_back(random.in(-bump, bump));
    }
    for (int z = 0; z < cells; ++z)
    {
      for (int x = 0; x < cells; ++x)
      {
        const auto a = at(x, z);
        const auto b = at(x, z + 1);
        const auto c = at(x + 1, z);
        const auto d = at(x + 1, z + 1);
        geometry.indices.insert(geometry.indices.end(), { a, b, c, c, b, d });
      }
    }
  }

  uint32_t Ground::at(const int x, const int z)
  {
    constexpr float half = cells * cell * 0.5f;

    return geometry.vertex({ x * cell - half, heights[static_cast<size_t>(z * (cells + 1) + x)], z * cell - half });
  }

  float Ground::height(const float x, const float z) const
  {
    constexpr float half = cells * cell * 0.5f;
    const float u = (x + half) / cell;
    const float w = (z + half) / cell;
    const int i = static_cast<int>(std::floor(u));
    const int j = static_cast<int>(std::floor(w));
    if (i < 0 || j < 0 || i >= cells || j >= cells)
    {
      return -1000.0f;
    }
    const float a = u - static_cast<float>(i);
    const float b = w - static_cast<float>(j);
    const auto h = [&](const int di, const int dj)
    {
      return heights[static_cast<size_t>((j + dj) * (cells + 1) + i + di)];
    };

    return a + b <= 1.0f ? h(0, 0) + a * (h(1, 0) - h(0, 0)) + b * (h(0, 1) - h(0, 0))
                         : h(1, 1) + (1 - a) * (h(0, 1) - h(1, 1)) + (1 - b) * (h(1, 0) - h(1, 1));
  }

  float sunk(Collider& body, const Kind kind, const Ground& ground)
  {
    float deepest = -1000.0f;
    for (const auto& point : surfaceOf(body, kind))
    {
      deepest = std::max(deepest, ground.height(point.x, point.z) - point.y);
    }

    return deepest;
  }

  float offBy(Collider& body, const Kind kind, const glm::vec3& point, const glm::vec3& normal)
  {
    if (kind != Kind::capsule)
    {
      return std::abs(insideBy(body, kind, point));
    }
    // A capsule's points are its caps' and side's lowest along the normal, some a little inside a tilted one.
    const auto turn = transformOf(body)->getOrientation();
    const glm::vec3 q = glm::inverse(turn) * (point + normal * 0.25f - body.getPosition());

    return glm::length(q - glm::vec3(0, std::clamp(q.y, -0.35f, 0.35f), 0));
  }
}
