#ifndef MESHQUERIES_H
#define MESHQUERIES_H

#include <glm/vec3.hpp>
#include <array>

class StaticMeshCollider;

// Scene queries against a static mesh's triangles, in world space. The collider's owner must have a Transform.
namespace meshQueries {
  // The nearest front face the ray meets within maxDistance, the front being the counter-clockwise side, or the
  // other one under a mirroring scale. A mesh has no inside, so a ray that starts behind a face passes through it.
  // dir must be unit length.
  [[nodiscard]] bool rayMesh(StaticMeshCollider& collider, const glm::vec3& origin, const glm::vec3& dir,
                             float maxDistance, float& t, glm::vec3& normal);

  // The point of a triangle, given in the world, that is nearest to point. It needs no area.
  [[nodiscard]] glm::dvec3 closestPoint(const glm::vec3& point, const std::array<glm::vec3, 3>& corners);

  // Whether any triangle comes within radius of center, from either side.
  [[nodiscard]] bool sphereOverlapsMesh(StaticMeshCollider& collider, const glm::vec3& center, float radius);
}

#endif //MESHQUERIES_H
