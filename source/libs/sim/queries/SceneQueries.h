#ifndef SCENEQUERIES_H
#define SCENEQUERIES_H

#include <SceneQueryTypes.h>
#include <glm/vec3.hpp>
#include <cstdint>
#include <vector>
#include <uuid.h>

class ObjectManager;

// Scene queries (rays, shape casts, overlaps) over the collider geometry. Lives in sim because it is query
// *behavior* over the data (the data/systems split), but scripting can't link sim - so the server app injects the
// statics scripts call into BindingContext as function pointers at startup. Their signatures therefore use only types
// both sim and scripting can see (data + glm + uuid) and must stay matched to BindingContext's.
class SceneQueries {
public:
  // Cast a ray (origin + normalized direction is computed internally) against every collider whose layer
  // is in layerMask. Returns true on the nearest hit within maxDistance, which may be infinite, writing the outputs
  // only then.
  // ignoreObject (nil = none) is skipped along with every collider on the same rigid body (or, for an
  // object with no body, its bodiless descendants), so a caster can exclude its own compound body. A
  // descendant with a rigid body of its own is a separate body and stays hittable. A ray that starts
  // inside a collider reports it at contact (distance 0), except a static mesh, which has no inside. Trigger
  // colliders are skipped unless includeTriggers.
  static bool raycast(ObjectManager& objectManager,
                      const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
                      uint32_t layerMask, const uuids::uuid& ignoreObject,
                      uuids::uuid& hitObject, glm::vec3& hitPoint, glm::vec3& hitNormal, float& hitDistance,
                      bool includeTriggers = false);

  // Collect the uuid of every object whose collider overlaps the sphere and whose layer is in layerMask.
  // ignoreObject (nil = none) is skipped along with its own body's colliders, and triggers are skipped, as in raycast.
  static void overlapSphere(ObjectManager& objectManager,
                            const glm::vec3& center, float radius, uint32_t layerMask,
                            const uuids::uuid& ignoreObject,
                            std::vector<uuids::uuid>& results, bool includeTriggers = false);

  // The queries below share raycast's layer, trigger and ignore rules. They answer nothing for non-finite input, a
  // zero direction, a negative distance or a shape with no size, and let no exception out. maxDistance alone may be
  // infinite, for no limit. A static mesh has no inside: overlapShape finds it when a triangle touches the shape, from either side, and
  // shapeCast meets only the fronts of its triangles.

  // Carry shape along direction and report what it meets first, within maxDistance. A shape that starts overlapping
  // hits at distance 0 with the normal against the cast and the point at its center. Ties go as in raycast.
  static bool shapeCast(ObjectManager& objectManager, const QueryShape& shape, const glm::vec3& direction,
                        float maxDistance, const QueryFilter& filter, QueryHit& hit);

  // Appends a hit for every object the ray meets, nearest first, ties in list order.
  static void raycastAll(ObjectManager& objectManager, const glm::vec3& origin, const glm::vec3& direction,
                         float maxDistance, const QueryFilter& filter, std::vector<QueryHit>& results);

  // Appends every object the shape overlaps, in list order. A sphere gives overlapSphere's answer.
  static void overlapShape(ObjectManager& objectManager, const QueryShape& shape, const QueryFilter& filter,
                           std::vector<uuids::uuid>& results);

  static bool shapeCastBruteForce(ObjectManager& objectManager, const QueryShape& shape, const glm::vec3& direction,
                                  float maxDistance, const QueryFilter& filter, QueryHit& hit);

  static void raycastAllBruteForce(ObjectManager& objectManager, const glm::vec3& origin, const glm::vec3& direction,
                                   float maxDistance, const QueryFilter& filter, std::vector<QueryHit>& results);

  static void overlapShapeBruteForce(ObjectManager& objectManager, const QueryShape& shape, const QueryFilter& filter,
                                     std::vector<uuids::uuid>& results);

  // The same answers found by trying every object, without the bounds tree. The tree's reference in tests.
  static bool raycastBruteForce(ObjectManager& objectManager,
                                const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
                                uint32_t layerMask, const uuids::uuid& ignoreObject,
                                uuids::uuid& hitObject, glm::vec3& hitPoint, glm::vec3& hitNormal, float& hitDistance,
                                bool includeTriggers = false);

  static void overlapSphereBruteForce(ObjectManager& objectManager,
                                      const glm::vec3& center, float radius, uint32_t layerMask,
                                      const uuids::uuid& ignoreObject,
                                      std::vector<uuids::uuid>& results, bool includeTriggers = false);
};



#endif //SCENEQUERIES_H
