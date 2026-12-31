#ifndef MESHSHAPEQUERIES_H
#define MESHSHAPEQUERIES_H

#include <glm/vec3.hpp>
#include <array>
#include <optional>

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

  struct MeshHit {
    glm::vec3 point{ 0 };
    glm::vec3 normal{ 0 };
    float distance = 0.0f;
  };

  // Whether any triangle touches the shape, from either side.
  [[nodiscard]] bool shapeOverlapsMesh(StaticMeshCollider& collider, const Shape& shape);

  // Where the shape, carried along the unit dir, first touches the mesh from in front within maxDistance: among the
  // triangles touched at once, one is not left through its front and one, maybe another on an outward edge, has the
  // contact on its front. So like a ray it passes through a face from behind. A shape that overlaps the mesh already is
  // the caller's to answer.
  [[nodiscard]] std::optional<MeshHit> castMesh(StaticMeshCollider& collider, const Shape& shape,
                                                const glm::vec3& dir, float maxDistance);
}

#endif //MESHSHAPEQUERIES_H
