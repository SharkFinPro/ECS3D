#ifndef COLLIDER_H
#define COLLIDER_H

#include "../Component.h"
#include <glm/vec3.hpp>
#include <nlohmann/json_fwd.hpp>
#include <uuid.h>
#include <cstdint>
#include <memory>
#include <string>

class Transform;

struct BoundingBox {
  uint64_t lastUpdateID = 0;
  float minX{};
  float maxX{};
  float minY{};
  float maxY{};
  float minZ{};
  float maxZ{};
};

// A new shape needs a case at every switch over ColliderType (the compiler warns about each) plus the two sites
// no switch covers: the managed ColliderShape enum (ScriptBridge/components/Collider.cs) and CollisionSystem's
// inert check.
enum class ColliderType {
  boxCollider,
  sphereCollider,
  capsuleCollider,
  cylinderCollider,
  convexMeshCollider,
  terrainCollider,
  staticMeshCollider
};

// Data-only: shape geometry (findFurthestPoint, bounding box). The GJK/EPA narrow phase that consumes it
// lives in sim, in collisions/NarrowPhase.
class Collider : public Component {
public:
  explicit Collider(ColliderType type, ComponentType subType);

  const BoundingBox& getBoundingBox();

  // Read-only view of whatever getBoundingBox() last computed: no dirty check, no recompute, so it never
  // writes m_boundingBox. Only safe where getBoundingBox() is known to have already warmed the cache for
  // every collider involved and nothing has moved a transform since - e.g. CollisionSystem's parallel
  // narrow phase, which warms every collider serially before the parallel region and defers collision
  // responses (which do move transforms) to a pass after it.
  [[nodiscard]] const BoundingBox& cachedBoundingBox() const;

  [[nodiscard]] ColliderType getColliderType() const;
  [[nodiscard]] bool isTerrain() const;

  // A terrain or a static mesh: a surface that never moves, whatever rigid body its object carries.
  [[nodiscard]] bool isStaticSurface() const;

  // A trigger still produces collision events but no physical response (no MTV correction, no
  // impulses) - a volume scripts can react to without it blocking anything. Shared by every collider
  // shape; each subclass threads it through its own serialize/loadFromJSON/pack/unpack. A static surface is
  // never a trigger: setting true on one is ignored.
  [[nodiscard]] bool isTrigger() const;
  void setIsTrigger(bool isTrigger);

  // Broad-phase filtering. layer is this collider's layer index (0-31); mask is the set of layers it
  // collides with (bit N = layer N). Two colliders interact only if each one's mask includes the other's
  // layer, so a pair on non-matching layers is skipped before any narrow-phase / event work. Threaded
  // through each subclass's serialize/loadFromJSON/pack/unpack like isTrigger.
  [[nodiscard]] uint32_t getLayer() const;
  void setLayer(uint32_t layer);

  [[nodiscard]] uint32_t getMask() const;
  void setMask(uint32_t mask);

  // How much of its approach speed a contact keeps, 0 to 1. A pair takes the larger of its two. Ignores a
  // non-finite value and clamps; a terrain has none, so setting it there is ignored.
  [[nodiscard]] float getBounciness() const;
  void setBounciness(float bounciness);

  // The PhysicsMaterial asset that replaces this collider's bounciness and its body's friction, nil for none. A
  // terrain takes its materials from its palette, so setting it there is ignored.
  [[nodiscard]] const uuids::uuid& getMaterial() const;
  void setMaterial(const uuids::uuid& material);

  // Collider gizmo rendering lives in ECS3DRender; m_renderCollider is a plain flag the editor toggles
  // and the render system reads. Shared by every collider shape; each subclass threads it through its
  // own serialize/loadFromJSON/pack/unpack.
  [[nodiscard]] bool getRenderCollider() const;
  void setRenderCollider(bool renderCollider);

  virtual glm::vec3 findFurthestPoint(const glm::vec3& direction) = 0;

  [[nodiscard]] virtual glm::vec3 getPosition() { return glm::vec3(0); }
  [[nodiscard]] virtual glm::vec3 getScale() { return glm::vec3(1); }
  [[nodiscard]] virtual glm::vec3 getRotation() { return glm::vec3(0); }

  // The owner transform's Transform::getWorldUpdateID. Throws if the owner has no transform. Writes nothing, so the
  // parallel narrow phase can ask it of a collider another thread is reading.
  [[nodiscard]] uint64_t getWorldUpdateID() const;

  // Moves whenever the collider's own geometry (offset, size, radius, hull) changes. Together with
  // getWorldUpdateID it tells a cache built from this collider's world geometry that it is stale.
  [[nodiscard]] uint64_t getGeometryRevision() const;

protected:
  std::weak_ptr<Transform> m_transform_ptr;

  ColliderType m_colliderType;

  BoundingBox m_boundingBox;

  // A subclass's own geometry (offset, size, radius) can change without the transform's update id
  // moving, so lastUpdateID alone can't tell getBoundingBox the cache is stale. Subclasses set this
  // through invalidateBoundingBox() wherever they change that geometry (setters, loadFromJSON, unpack).
  bool m_boundingBoxDirty = true;

  bool m_isTrigger = false;

  uint32_t m_layer = 0;
  uint32_t m_mask = 0xFFFFFFFFu;

  float m_bounciness = 0.0f;

  uuids::uuid m_material;

  bool m_renderCollider = false;

  void invalidateBoundingBox();

  // The "material" key of a collider's JSON: empty or absent for none.
  [[nodiscard]] std::string serializeMaterial() const;
  void loadMaterial(const nlohmann::json& componentData);

  // m_transform_ptr's target without lock()'s atomic ref-count traffic, for per-query hot paths like
  // findFurthestPoint. Throws if the owner has no transform.
  [[nodiscard]] Transform& cachedTransform();

private:
  // m_cachedTransformSource pins the control block m_cachedTransform came from, so a replaced transform
  // is detected and its address cannot be reused while the cache still points at it.
  Transform* m_cachedTransform = nullptr;
  std::weak_ptr<Transform> m_cachedTransformSource;

  uint64_t m_geometryRevision = 0;
};



#endif //COLLIDER_H
