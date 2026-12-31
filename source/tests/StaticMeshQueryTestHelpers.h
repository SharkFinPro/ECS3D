#ifndef STATICMESHQUERYTESTHELPERS_H
#define STATICMESHQUERYTESTHELPERS_H

#include <gtest/gtest.h>

#include "ShapeQueryTestHelpers.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace staticMeshFixtures {
  using namespace shapeFixtures;

  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;
  };

  struct Placing {
    glm::vec3 position{ 0 };
    glm::vec3 rotation{ 0 };
    glm::vec3 scale{ 1 };
  };

  struct Draw {
    std::mt19937 engine;

    float between(const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    }

    glm::vec3 vector(const float low, const float high)
    {
      const float x = between(low, high);
      const float y = between(low, high);
      const float z = between(low, high);

      return { x, y, z };
    }
  };

  // Two triangles a cell, front up.
  inline std::vector<uint32_t> gridIndices(const int side)
  {
    std::vector<uint32_t> indices;
    for (int z = 0; z < side; ++z)
    {
      for (int x = 0; x < side; ++x)
      {
        const auto a = static_cast<uint32_t>(z * (side + 1) + x);
        const auto b = a + static_cast<uint32_t>(side + 1);
        indices.insert(indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
      }
    }

    return indices;
  }

  // A grid of side x side cells over [0, side] in x and z, front up, its inner vertices jittered in the plane.
  inline Geometry grid(const int side, Draw& draw, const float height = 0.0f)
  {
    Geometry result;
    for (int z = 0; z <= side; ++z)
    {
      for (int x = 0; x <= side; ++x)
      {
        const bool inner = x > 0 && x < side && z > 0 && z < side;
        const float dx = inner ? draw.between(-0.3f, 0.3f) : 0.0f;
        const float dz = inner ? draw.between(-0.3f, 0.3f) : 0.0f;
        const float y = height > 0.0f ? draw.between(0.0f, height) : 0.0f;
        result.positions.emplace_back(static_cast<float>(x) + dx, y, static_cast<float>(z) + dz);
      }
    }
    result.indices = gridIndices(side);

    return result;
  }

  inline Geometry soup(const int triangles, Draw& draw)
  {
    Geometry result;
    for (int i = 0; i < triangles; ++i)
    {
      const glm::vec3 center = draw.vector(-4.0f, 4.0f);
      for (int corner = 0; corner < 3; ++corner)
      {
        result.indices.push_back(static_cast<uint32_t>(result.positions.size()));
        result.positions.push_back(center + draw.vector(-1.5f, 1.5f));
      }
    }

    return result;
  }

  // Closed, front outward, from -1 to 1.
  inline Geometry cube()
  {
    Geometry result;
    for (int corner = 0; corner < 8; ++corner)
    {
      result.positions.emplace_back((corner & 1) != 0 ? 1.0f : -1.0f, (corner & 2) != 0 ? 1.0f : -1.0f,
                                    (corner & 4) != 0 ? 1.0f : -1.0f);
    }
    result.indices = { 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4,
                       2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5 };

    return result;
  }

  inline std::shared_ptr<Object> addMesh(const fixtures::Scene& scene, const Geometry& geometry,
                                         const Placing& placing = {})
  {
    const auto object = fixtures::addObject(scene, "Mesh", placing.position, placing.scale);
    fixtures::transformOf(object)->setRotation(placing.rotation);
    const auto collider = std::make_shared<StaticMeshCollider>();
    object->addComponent(collider);
    EXPECT_TRUE(collider->setMesh(geometry.positions, geometry.indices));

    return object;
  }

  inline std::shared_ptr<StaticMeshCollider> colliderOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<StaticMeshCollider>(ComponentType::collider);
  }

  inline glm::dmat4 matrixOf(const Placing& placing)
  {
    const glm::dvec3 turn = glm::radians(glm::dvec3(placing.rotation));

    return glm::translate(glm::dmat4(1), glm::dvec3(placing.position))
           * glm::rotate(glm::dmat4(1), turn.z, { 0, 0, 1 }) * glm::rotate(glm::dmat4(1), turn.y, { 0, 1, 0 })
           * glm::rotate(glm::dmat4(1), turn.x, { 1, 0, 0 }) * glm::scale(glm::dmat4(1), glm::dvec3(placing.scale));
  }

  // The triangles in the world, front counter-clockwise.
  inline std::vector<std::array<glm::dvec3, 3>> worldTriangles(const Geometry& geometry, const Placing& placing)
  {
    const glm::dmat4 matrix = matrixOf(placing);
    const bool mirrored = placing.scale.x * placing.scale.y * placing.scale.z < 0.0f;
    std::vector<std::array<glm::dvec3, 3>> result;
    for (size_t i = 0; i < geometry.indices.size(); i += 3)
    {
      std::array<glm::dvec3, 3> corners;
      for (size_t corner = 0; corner < 3; ++corner)
      {
        corners[corner] = glm::dvec3(matrix * glm::dvec4(geometry.positions[geometry.indices[i + corner]], 1.0));
      }
      if (mirrored)
      {
        std::swap(corners[1], corners[2]);
      }
      result.push_back(corners);
    }

    return result;
  }

  inline double segmentDistance(const glm::dvec3& point, const glm::dvec3& a, const glm::dvec3& b)
  {
    const double length = glm::dot(b - a, b - a);
    const double along = length > 0.0 ? glm::clamp(glm::dot(point - a, b - a) / length, 0.0, 1.0) : 0.0;

    return glm::distance(point, a + (b - a) * along);
  }

  inline double triangleDistance(const glm::dvec3& point, const std::array<glm::dvec3, 3>& triangle)
  {
    const auto& [a, b, c] = triangle;
    const glm::dvec3 normal = glm::normalize(glm::cross(b - a, c - a));
    const glm::dvec3 foot = point - normal * glm::dot(point - a, normal);
    const bool within = glm::dot(glm::cross(b - a, foot - a), normal) >= 0.0
                        && glm::dot(glm::cross(c - b, foot - b), normal) >= 0.0
                        && glm::dot(glm::cross(a - c, foot - c), normal) >= 0.0;

    return within ? glm::distance(point, foot)
                  : glm::min(segmentDistance(point, a, b),
                             glm::min(segmentDistance(point, b, c), segmentDistance(point, c, a)));
  }

  inline double bruteDistance(const std::vector<std::array<glm::dvec3, 3>>& triangles, const glm::dvec3& point)
  {
    double best = std::numeric_limits<double>::max();
    for (const auto& triangle : triangles)
    {
      best = glm::min(best, triangleDistance(point, triangle));
    }

    return best;
  }

  inline std::optional<QueryHit> ray(const fixtures::Scene& scene, const glm::vec3& origin, const glm::vec3& direction,
                                     const float length = 1000.0f, const QueryFilter& filter = {})
  {
    QueryHit hit;
    const bool found = SceneQueries::raycast(*scene.objectManager, origin, direction, length, filter.layerMask,
                                             filter.ignoreObject, hit.object, hit.point, hit.normal, hit.distance);

    return found ? std::optional(hit) : std::nullopt;
  }

  inline bool sphereTouches(const fixtures::Scene& scene, const glm::vec3& center, const float radius)
  {
    std::vector<uuids::uuid> results;
    SceneQueries::overlapSphere(*scene.objectManager, center, radius, 0xFFFFFFFFu, {}, results);

    return !results.empty();
  }

  inline Placing randomPlacing(Draw& draw)
  {
    Placing placing{ draw.vector(-20.0f, 20.0f), draw.vector(-180.0f, 180.0f), draw.vector(0.3f, 3.0f) };
    for (int axis = 0; axis < 3; ++axis)
    {
      if (draw.engine() % 3 == 0)
      {
        placing.scale[axis] = -placing.scale[axis];
      }
    }

    return placing;
  }
}

#endif //STATICMESHQUERYTESTHELPERS_H
