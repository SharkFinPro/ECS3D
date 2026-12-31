#ifndef QUERYINTERNAL_H
#define QUERYINTERNAL_H

#include <objects/components/collisions/CapsuleCollider.h>
#include <glm/vec3.hpp>
#include <uuid.h>
#include <cstdint>
#include <memory>

class Collider;
class Object;
class ObjectManager;
class RigidBody;
class Transform;

// What SceneQueries.cpp and ShapeQueries.cpp share; not part of the query interface.
namespace queryDetail {
  // The object's collider if a query tests it: on a masked layer, and not a trigger unless triggers were asked for.
  [[nodiscard]] std::shared_ptr<Collider> queryCollider(const std::shared_ptr<Object>& object, uint32_t layerMask,
                                                        bool includeTriggers);

  // What a caster's ignoreObject excludes: the object itself and whatever shares its body - the same
  // non-null rigid body, or, when it has none, its own bodiless descendants. A descendant with a rigid
  // body of its own is a different body and stays hittable.
  class IgnoredBody {
  public:
    IgnoredBody(const ObjectManager& objectManager, const uuids::uuid& ignoreObject);

    [[nodiscard]] bool skips(const std::shared_ptr<Object>& candidate) const;

  private:
    uuids::uuid m_uuid;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<RigidBody> m_body;
  };

  // dir must be normalized. Each writes the nearest forward hit, 0 when the origin is inside.
  [[nodiscard]] bool raySphere(const glm::vec3& origin, const glm::vec3& dir, const glm::vec3& center, float radius,
                               float maxDistance, float& tHit, glm::vec3& normal);

  [[nodiscard]] bool rayCapsule(const glm::vec3& origin, const glm::vec3& dir, const CapsuleSegment& segment,
                                float radius, float maxDistance, float& tHit, glm::vec3& normal);

  // These two take any collider shape; the caller has checked the owner has a Transform.
  [[nodiscard]] bool rayCollider(const std::shared_ptr<Collider>& collider, const Transform& transform,
                                 const glm::vec3& origin, const glm::vec3& dir, float maxDistance, float& t,
                                 glm::vec3& normal);

  [[nodiscard]] bool sphereOverlapsCollider(const std::shared_ptr<Collider>& collider, const Transform& transform,
                                            const glm::vec3& center, float radius);

  [[nodiscard]] bool isFinite(const glm::vec3& value);

  // An unlimited distance becomes the longest finite one, since a terrain ray refuses an infinite length.
  [[nodiscard]] float finiteReach(float maxDistance);
}

#endif //QUERYINTERNAL_H
