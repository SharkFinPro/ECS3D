#ifndef MESHSHAPEQUERIES_H
#define MESHSHAPEQUERIES_H

#include <glm/vec3.hpp>
#include <array>

class StaticMeshCollider;

// A sphere, box or capsule against a static mesh's triangles. The collider's owner must have a Transform.
namespace meshQueries {
  struct Shape {
    glm::vec3 center{ 0 };
    // A sphere or capsule is everything within radius of center +- spine.
    glm::vec3 spine{ 0 };
    float radius = 0.0f;
    // A box instead, when true: unit axes and the half extent along each.
    bool box = false;
    std::array<glm::vec3, 3> axes{};
    std::array<float, 3> halfExtents{};
  };

  // Whether any triangle touches the shape, from either side.
  [[nodiscard]] bool shapeOverlapsMesh(StaticMeshCollider& collider, const Shape& shape);
}

#endif //MESHSHAPEQUERIES_H
