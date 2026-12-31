#include "SceneQueries.h"
#include "ColliderBounds.h"
#include "HullQueries.h"
#include "MeshQueries.h"
#include "QueryCache.h"
#include "QueryInternal.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/Terrain.h>
#include <terrain/TerrainRaycast.h>
#include <terrain/TerrainSampling.h>
#include <terrain/TerrainTypes.h>
#include <terrain/TerrainVolume.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

using namespace queryDetail;

namespace {
  constexpr float kEpsilon = 1e-8f;
}

namespace queryDetail {
  // The object's collider if a query tests it: on a masked layer, and not a trigger unless triggers were asked for.
  std::shared_ptr<Collider> queryCollider(const std::shared_ptr<Object>& object, const uint32_t layerMask,
                                          const bool includeTriggers)
  {
    auto collider = object->getComponent<Collider>(ComponentType::collider);
    if (!collider || (layerMask & (1u << collider->getLayer())) == 0u || (!includeTriggers && collider->isTrigger()))
    {
      return nullptr;
    }

    return collider;
  }

  // Ray vs sphere. dir must be normalized. Writes the nearest forward hit distance + surface normal.
  bool raySphere(const glm::vec3& origin, const glm::vec3& dir, const glm::vec3& center, const float radius,
                 const float maxDistance, float& tHit, glm::vec3& normal)
  {
    const glm::vec3 oc = origin - center;
    const float b = dot(oc, dir);
    const float c = dot(oc, oc) - radius * radius;
    const float discriminant = b * b - c;

    if (discriminant < 0.0f)
    {
      return false;
    }

    const float sq = std::sqrt(discriminant);
    const float tNear = -b - sq;
    const float tFar = -b + sq;

    if (tFar < 0.0f)
    {
      return false; // sphere entirely behind the origin
    }

    // Origin inside the sphere (near root behind us) -> report contact at the origin, so a ray started
    // inside a collider (e.g. a body resting on/penetrating it) still detects it.
    const float t = std::max(tNear, 0.0f);
    if (t > maxDistance)
    {
      return false;
    }

    tHit = t;
    const glm::vec3 offset = (origin + dir * t) - center;
    const float offsetLength = length(offset);
    normal = offsetLength > kEpsilon ? offset / offsetLength : -dir;
    return true;
  }
}

namespace {
  // Ray vs the side of a capsule's core segment, clipped to the segment: the finite cylinder between the end
  // spheres. Same inside-the-shape convention as raySphere. dir must be normalized.
  bool rayCapsuleSide(const glm::vec3& origin, const glm::vec3& dir, const CapsuleSegment& segment, const float radius,
                      const float maxDistance, float& tHit, glm::vec3& normal)
  {
    const glm::vec3 span = segment.end - segment.start;
    const float spanLength = length(span);
    if (spanLength < kEpsilon)
    {
      return false;
    }

    const glm::vec3 axis = span / spanLength;
    const glm::vec3 oc = origin - segment.start;
    const glm::vec3 originPerp = oc - axis * dot(oc, axis);
    const glm::vec3 dirPerp = dir - axis * dot(dir, axis);

    const float a = dot(dirPerp, dirPerp);
    if (a < kEpsilon)
    {
      // Parallel to the axis: the side is never crossed, but a ray that starts inside the shaft is already in
      // contact, like the other shapes. Anything else meets only the end spheres.
      const float along = dot(oc, axis);
      if (dot(originPerp, originPerp) > radius * radius || along < 0.0f || along > spanLength)
      {
        return false;
      }

      tHit = 0.0f;
      normal = -dir;
      return true;
    }

    const float b = dot(originPerp, dirPerp);
    const float discriminant = b * b - a * (dot(originPerp, originPerp) - radius * radius);
    if (discriminant < 0.0f)
    {
      return false;
    }

    const float tNear = (-b - std::sqrt(discriminant)) / a;
    const float tFar = (-b + std::sqrt(discriminant)) / a;
    const float t = std::max(tNear, 0.0f);
    if (tFar < 0.0f || t > maxDistance)
    {
      return false;
    }

    const glm::vec3 point = origin + dir * t;
    const float along = dot(point - segment.start, axis);
    if (along < 0.0f || along > spanLength)
    {
      return false;
    }

    const glm::vec3 offset = point - (segment.start + axis * along);
    const float offsetLength = length(offset);
    tHit = t;
    normal = offsetLength > kEpsilon ? offset / offsetLength : -dir;
    return true;
  }
}

namespace queryDetail {
  // Ray vs capsule: the nearest hit among its side and its two end spheres. dir must be normalized.
  bool rayCapsule(const glm::vec3& origin, const glm::vec3& dir, const CapsuleSegment& segment, const float radius,
                  const float maxDistance, float& tHit, glm::vec3& normal)
  {
    bool hit = false;
    float nearest = maxDistance;

    float t = 0.0f;
    glm::vec3 hitNormal(0.0f);

    // Reads t and hitNormal only after the query that wrote them has returned: passing them alongside the
    // query's result in one call would leave the order of evaluation unspecified.
    const auto consider = [&](const bool found)
    {
      if (found && t <= nearest)
      {
        hit = true;
        nearest = t;
        tHit = t;
        normal = hitNormal;
      }
    };

    consider(rayCapsuleSide(origin, dir, segment, radius, nearest, t, hitNormal));
    consider(raySphere(origin, dir, segment.start, radius, nearest, t, hitNormal));
    consider(raySphere(origin, dir, segment.end, radius, nearest, t, hitNormal));

    return hit;
  }
}

namespace {
  float distanceSquaredToSegment(const glm::vec3& point, const CapsuleSegment& segment)
  {
    const glm::vec3 span = segment.end - segment.start;
    const float spanSquared = dot(span, span);
    const float along = spanSquared > kEpsilon ? std::clamp(dot(point - segment.start, span) / spanSquared, 0.0f, 1.0f)
                                               : 0.0f;
    const glm::vec3 delta = point - (segment.start + span * along);

    return dot(delta, delta);
  }

  // Ray vs the curved side of a solid cylinder, clipped to its caps. dir must be normalized and the origin outside.
  bool rayCylinderSide(const glm::vec3& origin, const glm::vec3& dir, const CylinderSupport& cylinder,
                       const float maxDistance, float& tHit, glm::vec3& normal)
  {
    const glm::vec3 oc = origin - cylinder.center;
    const float originAlong = dot(oc, cylinder.axis);
    const glm::vec3 originPerp = oc - cylinder.axis * originAlong;
    const float dirAlong = dot(dir, cylinder.axis);
    const glm::vec3 dirPerp = dir - cylinder.axis * dirAlong;

    // Parallel to the axis: the side is never crossed.
    const float a = dot(dirPerp, dirPerp);
    if (a < kEpsilon)
    {
      return false;
    }

    const float b = dot(originPerp, dirPerp);
    const float discriminant = b * b - a * (dot(originPerp, originPerp) - cylinder.radius * cylinder.radius);
    if (discriminant < 0.0f)
    {
      return false;
    }

    const float t = (-b - std::sqrt(discriminant)) / a;
    if (t < 0.0f || t > maxDistance || std::abs(originAlong + dirAlong * t) > cylinder.halfHeight)
    {
      return false;
    }

    const glm::vec3 offset = originPerp + dirPerp * t;
    const float offsetLength = length(offset);
    tHit = t;
    normal = offsetLength > kEpsilon ? offset / offsetLength : -dir;
    return true;
  }

  // Ray vs one flat cap disc of a solid cylinder; sign picks the +axis or -axis cap. dir must be normalized.
  bool rayCylinderCap(const glm::vec3& origin, const glm::vec3& dir, const CylinderSupport& cylinder,
                      const float sign, const float maxDistance, float& tHit, glm::vec3& normal)
  {
    const float dirAlong = dot(dir, cylinder.axis);
    if (std::abs(dirAlong) < kEpsilon)
    {
      return false;
    }

    const glm::vec3 oc = origin - cylinder.center;
    const float originAlong = dot(oc, cylinder.axis);
    const float t = (sign * cylinder.halfHeight - originAlong) / dirAlong;
    if (t < 0.0f || t > maxDistance)
    {
      return false;
    }

    const glm::vec3 radial = oc + dir * t - cylinder.axis * (originAlong + dirAlong * t);
    if (dot(radial, radial) > cylinder.radius * cylinder.radius)
    {
      return false;
    }

    tHit = t;
    normal = cylinder.axis * sign;
    return true;
  }

  // Ray vs a solid cylinder: the nearest hit among its side and its two flat caps. A ray that starts inside reports
  // contact at the origin, like the other shapes. dir must be normalized.
  bool rayCylinder(const glm::vec3& origin, const glm::vec3& dir, const CylinderSupport& cylinder,
                   const float maxDistance, float& tHit, glm::vec3& normal)
  {
    if (cylinder.radius < kEpsilon || cylinder.halfHeight < kEpsilon)
    {
      return false;
    }

    const glm::vec3 oc = origin - cylinder.center;
    const float originAlong = dot(oc, cylinder.axis);
    const glm::vec3 originPerp = oc - cylinder.axis * originAlong;
    if (std::abs(originAlong) <= cylinder.halfHeight
        && dot(originPerp, originPerp) <= cylinder.radius * cylinder.radius)
    {
      tHit = 0.0f;
      normal = -dir;
      return maxDistance >= 0.0f;
    }

    bool hit = false;
    float nearest = maxDistance;

    float t = 0.0f;
    glm::vec3 hitNormal(0.0f);

    // Same ordering concern as rayCapsule: t and hitNormal are read after the query that wrote them returns.
    const auto consider = [&](const bool found)
    {
      if (found && t <= nearest)
      {
        hit = true;
        nearest = t;
        tHit = t;
        normal = hitNormal;
      }
    };

    consider(rayCylinderSide(origin, dir, cylinder, nearest, t, hitNormal));
    consider(rayCylinderCap(origin, dir, cylinder, 1.0f, nearest, t, hitNormal));
    consider(rayCylinderCap(origin, dir, cylinder, -1.0f, nearest, t, hitNormal));

    return hit;
  }

  // Whether a sphere overlaps a solid cylinder, via the closest point on the cylinder to the sphere center.
  bool sphereOverlapsCylinder(const glm::vec3& center, const float radius, const CylinderSupport& cylinder)
  {
    const glm::vec3 delta = center - cylinder.center;
    const float along = std::clamp(dot(delta, cylinder.axis), -cylinder.halfHeight, cylinder.halfHeight);
    glm::vec3 radial = delta - cylinder.axis * dot(delta, cylinder.axis);
    const float radialLength = length(radial);
    if (radialLength > cylinder.radius)
    {
      radial *= cylinder.radius / radialLength;
    }

    const glm::vec3 closest = cylinder.center + cylinder.axis * along + radial;
    const glm::vec3 offset = center - closest;
    return dot(offset, offset) <= radius * radius;
  }

  // Ray vs oriented box, via the box's world matrix: bring the ray into the box's local [-1,1]^3 space
  // (the transform is linear, so the ray parameter t is preserved and is world distance since dir is
  // normalized) and slab-test. dir must be normalized.
  bool rayBox(const glm::vec3& origin, const glm::vec3& dir, const glm::mat4& boxMatrix,
              const float maxDistance, float& tHit, glm::vec3& normal)
  {
    const glm::mat4 inverseMatrix = inverse(boxMatrix);
    const glm::vec3 localOrigin = glm::vec3(inverseMatrix * glm::vec4(origin, 1.0f));
    const glm::vec3 localDir = glm::vec3(inverseMatrix * glm::vec4(dir, 0.0f));

    float tMin = -std::numeric_limits<float>::max();
    float tMax = std::numeric_limits<float>::max();
    int hitAxis = -1;
    float hitSign = 1.0f;

    for (int axis = 0; axis < 3; ++axis)
    {
      if (std::abs(localDir[axis]) < kEpsilon)
      {
        // Ray parallel to this slab: miss if it starts outside the slab.
        if (localOrigin[axis] < -1.0f || localOrigin[axis] > 1.0f)
        {
          return false;
        }
        continue;
      }

      const float inv = 1.0f / localDir[axis];
      float t1 = (-1.0f - localOrigin[axis]) * inv; // -1 face
      float t2 = (1.0f - localOrigin[axis]) * inv;  // +1 face
      float entrySign = -1.0f;                      // entering the -1 face -> local normal -axis
      if (t1 > t2)
      {
        std::swap(t1, t2);
        entrySign = 1.0f; // entering the +1 face -> local normal +axis
      }

      if (t1 > tMin)
      {
        tMin = t1;
        hitAxis = axis;
        hitSign = entrySign;
      }
      tMax = std::min(tMax, t2);

      if (tMin > tMax)
      {
        return false;
      }
    }

    // tMax < 0 means the whole box is behind the origin. tMin < 0 <= tMax means the origin is inside the
    // box -> report contact at the origin (t = 0), so a ray started inside a collider still detects it.
    if (hitAxis < 0 || tMax < 0.0f)
    {
      return false;
    }

    const float t = std::max(tMin, 0.0f);
    if (t > maxDistance)
    {
      return false;
    }

    glm::vec3 localNormal(0.0f);
    localNormal[hitAxis] = hitSign;

    // Transform the local face normal to world with the normal matrix (inverse-transpose of the linear
    // part), so non-uniform box scale doesn't skew it.
    tHit = t;
    normal = normalize(glm::mat3(transpose(inverseMatrix)) * localNormal);
    return true;
  }

  bool spheresOverlap(SphereCollider& sphere, const glm::vec3& center, const float radius)
  {
    const glm::vec3 delta = sphere.getPosition() - center;
    const float combined = sphere.getRadius() + radius;

    return dot(delta, delta) <= combined * combined;
  }

  // Whether a sphere overlaps an oriented box, via the closest point on the box to the sphere centre.
  bool sphereOverlapsBox(const glm::vec3& center, const float radius, const glm::mat4& boxMatrix)
  {
    // Box centre + the (scaled) axes are the columns of the world matrix; length of each column is the
    // half-extent along that axis, the normalized column is the axis direction.
    const glm::vec3 boxCenter = glm::vec3(boxMatrix[3]);
    const glm::vec3 delta = center - boxCenter;

    glm::vec3 closest = boxCenter;
    for (int axis = 0; axis < 3; ++axis)
    {
      const glm::vec3 column = glm::vec3(boxMatrix[axis]);
      const float extent = length(column);
      if (extent < kEpsilon)
      {
        continue;
      }

      const glm::vec3 direction = column / extent;
      const float distance = std::clamp(dot(delta, direction), -extent, extent);
      closest += direction * distance;
    }

    return dot(center - closest, center - closest) <= radius * radius;
  }

  // Ray vs terrain in the terrain's local space (placed by the owner's position and rotation, never its scale).
  // Rotation keeps lengths, so the local hit distance is the world distance. The caller passes a normalized dir.
  bool rayTerrain(const Terrain& terrain, const Transform& transform, const glm::vec3& origin, const glm::vec3& dir,
                  const float maxDistance, float& tHit, glm::vec3& normal)
  {
    const auto volume = terrain.volume();
    if (!volume || !terrain.getCollisionEnabled())
    {
      return false;
    }

    const glm::quat orientation = transform.getOrientation();
    const glm::quat inverseOrientation = glm::inverse(orientation);
    const auto hit = terrain::raycast(*volume, inverseOrientation * (origin - transform.getPosition()),
                                      inverseOrientation * dir, maxDistance);
    if (!hit)
    {
      return false;
    }

    tHit = hit->distance;
    normal = orientation * hit->normal;
    return true;
  }

  constexpr float saturatedReach = 0.75f;
  constexpr float maxFallbackReach = 1.0e6f;

  // Whether a sphere overlaps terrain. The distance field saturates at the band, and in a cell whose upper corner is
  // clamped the reading overshoots, so a saturated reading only proves the ground is about 0.8 of the band away.
  // Below the band the reading is trusted. At it, a sphere no wider than 0.75 of the band cannot hold ground, while a
  // wider one casts a ray along each local axis and counts a hit within the radius, an approximation that can miss
  // ground off those axes.
  bool sphereOverlapsTerrain(const Terrain& terrain, const Transform& transform, const glm::vec3& center,
                             const float radius)
  {
    const auto volume = terrain.volume();
    if (!volume || !terrain.getCollisionEnabled())
    {
      return false;
    }

    const glm::vec3 local = glm::inverse(transform.getOrientation()) * (center - transform.getPosition());
    const float bandWidth = terrain::bandVoxels * volume->voxelSize();

    terrain::Sampler sampler(*volume);
    const float distance = sampler.metricDistance(local);
    if (distance < bandWidth)
    {
      return distance <= radius;
    }

    if (radius <= saturatedReach * bandWidth)
    {
      return false;
    }

    // raycast rejects a non-finite length, so an unbounded radius reaches as far as a large finite ray.
    const float reach = std::min(radius, maxFallbackReach);

    for (int axis = 0; axis < 3; ++axis)
    {
      for (const float sign : { -1.0f, 1.0f })
      {
        glm::vec3 direction(0.0f);
        direction[axis] = sign;
        if (terrain::raycast(*volume, local, direction, reach))
        {
          return true;
        }
      }
    }

    return false;
  }
}

namespace queryDetail {
  // Ray vs one collider, whatever its shape. The caller has checked the owner has a Transform.
  bool rayCollider(const std::shared_ptr<Collider>& collider, const Transform& transform, const glm::vec3& origin,
                   const glm::vec3& dir, const float maxDistance, float& t, glm::vec3& normal)
  {
    switch (collider->getColliderType())
    {
      case ColliderType::sphereCollider:
      {
        const auto sphere = std::dynamic_pointer_cast<SphereCollider>(collider);
        return sphere && raySphere(origin, dir, sphere->getPosition(), sphere->getRadius(), maxDistance, t, normal);
      }
      case ColliderType::capsuleCollider:
      {
        const auto capsule = std::dynamic_pointer_cast<CapsuleCollider>(collider);
        return capsule && rayCapsule(origin, dir, capsule->getSegment(), capsule->getRadius(), maxDistance, t, normal);
      }
      case ColliderType::boxCollider:
      {
        const auto box = std::dynamic_pointer_cast<BoxCollider>(collider);
        return box && rayBox(origin, dir, boxWorldMatrix(*box), maxDistance, t, normal);
      }
      case ColliderType::convexMeshCollider:
      {
        const auto hull = std::dynamic_pointer_cast<ConvexMeshCollider>(collider);
        return hull && hullQueries::rayHull(origin, dir, hull->getWorldVertices(), hull->getHull().indices,
                                            maxDistance, t, normal);
      }
      case ColliderType::cylinderCollider:
      {
        const auto cylinder = std::dynamic_pointer_cast<CylinderCollider>(collider);
        return cylinder && rayCylinder(origin, dir, cylinder->getWorldSupport(), maxDistance, t, normal);
      }
      case ColliderType::staticMeshCollider:
      {
        const auto mesh = std::dynamic_pointer_cast<StaticMeshCollider>(collider);
        return mesh && meshQueries::rayMesh(*mesh, origin, dir, maxDistance, t, normal);
      }
      case ColliderType::terrainCollider:
      {
        const auto terrain = std::dynamic_pointer_cast<Terrain>(collider);
        return terrain && rayTerrain(*terrain, transform, origin, dir, maxDistance, t, normal);
      }
    }

    return false;
  }

  // Whether a sphere overlaps one collider, whatever its shape. The caller has checked the owner has a Transform.
  bool sphereOverlapsCollider(const std::shared_ptr<Collider>& collider, const Transform& transform,
                              const glm::vec3& center, const float radius)
  {
    switch (collider->getColliderType())
    {
      case ColliderType::sphereCollider:
      {
        const auto sphere = std::dynamic_pointer_cast<SphereCollider>(collider);
        return sphere && spheresOverlap(*sphere, center, radius);
      }
      case ColliderType::capsuleCollider:
      {
        const auto capsule = std::dynamic_pointer_cast<CapsuleCollider>(collider);
        const float combined = capsule ? capsule->getRadius() + radius : 0.0f;
        return capsule && distanceSquaredToSegment(center, capsule->getSegment()) <= combined * combined;
      }
      case ColliderType::boxCollider:
      {
        const auto box = std::dynamic_pointer_cast<BoxCollider>(collider);
        return box && sphereOverlapsBox(center, radius, boxWorldMatrix(*box));
      }
      case ColliderType::convexMeshCollider:
      {
        const auto hull = std::dynamic_pointer_cast<ConvexMeshCollider>(collider);
        return hull && hullQueries::sphereOverlapsHull(center, radius, hull->getWorldVertices(),
                                                       hull->getHull().indices);
      }
      case ColliderType::cylinderCollider:
      {
        const auto cylinder = std::dynamic_pointer_cast<CylinderCollider>(collider);
        return cylinder && sphereOverlapsCylinder(center, radius, cylinder->getWorldSupport());
      }
      case ColliderType::staticMeshCollider:
      {
        const auto mesh = std::dynamic_pointer_cast<StaticMeshCollider>(collider);
        return mesh && meshQueries::sphereOverlapsMesh(*mesh, center, radius);
      }
      case ColliderType::terrainCollider:
      {
        const auto terrain = std::dynamic_pointer_cast<Terrain>(collider);
        return terrain && sphereOverlapsTerrain(*terrain, transform, center, radius);
      }
    }

    return false;
  }

  IgnoredBody::IgnoredBody(const ObjectManager& objectManager, const uuids::uuid& ignoreObject)
    : m_uuid(ignoreObject),
      m_object(objectManager.getObjectByUUID(ignoreObject))
  {
    if (m_object)
    {
      m_body = m_object->getComponent<RigidBody>(ComponentType::rigidBody);
    }
  }

  bool IgnoredBody::skips(const std::shared_ptr<Object>& candidate) const
  {
    if (candidate->getUUID() == m_uuid)
    {
      return true;
    }

    if (!m_object)
    {
      return false;
    }

    const auto candidateBody = candidate->findComponent<RigidBody>(ComponentType::rigidBody);
    if (m_body)
    {
      return candidateBody == m_body.get();
    }

    return !candidateBody && m_object->isAncestorOf(candidate);
  }
}

namespace {
  struct Ray {
    glm::vec3 origin;
    glm::vec3 dir;
    uint32_t layerMask;
    bool includeTriggers;
  };

  struct RayBest {
    uuids::uuid& object;
    glm::vec3& point;
    glm::vec3& normal;
    float& distance;
    float nearest;
    uint64_t order = 0;
    bool found = false;
  };

  // order grows with the object's place in the list. A tie goes to the later object, however they are tried.
  void castAt(const std::shared_ptr<Object>& object, const uint64_t order, const Ray& ray, const IgnoredBody& ignored,
              RayBest& best)
  {
    if (ignored.skips(object))
    {
      return;
    }

    const auto collider = queryCollider(object, ray.layerMask, ray.includeTriggers);
    if (!collider)
    {
      return;
    }

    float t = 0.0f;
    glm::vec3 normal(0.0f);

    // The shapes resolve their world placement through accessors that throw when the object has no
    // Transform. This runs from a script binding on the tick loop, where a native exception would unwind
    // through managed frames.
    const auto transform = object->findComponent<Transform>(ComponentType::transform);
    const bool hit = transform && rayCollider(collider, *transform, ray.origin, ray.dir, best.nearest, t, normal);

    if (hit && t <= best.nearest && (!best.found || t < best.nearest || order > best.order))
    {
      best.found = true;
      best.order = order;
      best.nearest = t;
      best.object = object->getUUID();
      best.point = ray.origin + ray.dir * t;
      best.normal = normal;
      best.distance = t;
    }
  }

  void overlapAt(const std::shared_ptr<Object>& object, const glm::vec3& center, const float radius,
                 const uint32_t layerMask, const bool includeTriggers, const IgnoredBody& ignored,
                 std::vector<uuids::uuid>& results)
  {
    if (ignored.skips(object))
    {
      return;
    }

    const auto collider = queryCollider(object, layerMask, includeTriggers);
    if (!collider)
    {
      return;
    }

    // Guarded like castAt, and for the same reason.
    const auto transform = object->findComponent<Transform>(ComponentType::transform);
    if (transform && sphereOverlapsCollider(collider, *transform, center, radius))
    {
      results.push_back(object->getUUID());
    }
  }
}

namespace queryDetail {
  [[nodiscard]] bool isFinite(const glm::vec3& value)
  {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
  }

  float finiteReach(const float maxDistance)
  {
    return std::min(maxDistance, std::numeric_limits<float>::max());
  }
}

bool SceneQueries::raycast(ObjectManager& objectManager,
                           const glm::vec3& origin, const glm::vec3& direction, const float maxDistance,
                           const uint32_t layerMask, const uuids::uuid& ignoreObject,
                           uuids::uuid& hitObject, glm::vec3& hitPoint, glm::vec3& hitNormal, float& hitDistance,
                           const bool includeTriggers)
{
  const float dirLength = length(direction);
  if (dirLength < kEpsilon)
  {
    return false;
  }
  const glm::vec3 dir = direction / dirLength;

  // The box tests cannot reason about these inputs, so everything is tried.
  if (!isFinite(origin) || !isFinite(dir) || !(std::abs(dot(dir, dir) - 1.0f) < 0.01f) || !(maxDistance >= 0.0f))
  {
    return raycastBruteForce(objectManager, origin, direction, maxDistance, layerMask, ignoreObject,
                             hitObject, hitPoint, hitNormal, hitDistance, includeTriggers);
  }

  const float reach = finiteReach(maxDistance);
  QueryCache& cache = QueryCache::of(objectManager);
  const auto& candidates = cache.alongRay(origin, dir, reach);

  const IgnoredBody ignored(objectManager, ignoreObject);
  const Ray ray{ origin, dir, layerMask, includeTriggers };
  RayBest best{ hitObject, hitPoint, hitNormal, hitDistance, reach };

  for (const auto& [object, order, entry] : candidates)
  {
    if (entry <= best.nearest)
    {
      castAt(object->shared_from_this(), order, ray, ignored, best);
    }
  }

  return best.found;
}

bool SceneQueries::raycastBruteForce(ObjectManager& objectManager,
                                     const glm::vec3& origin, const glm::vec3& direction, const float maxDistance,
                                     const uint32_t layerMask, const uuids::uuid& ignoreObject,
                                     uuids::uuid& hitObject, glm::vec3& hitPoint, glm::vec3& hitNormal,
                                     float& hitDistance, const bool includeTriggers)
{
  const float dirLength = length(direction);
  if (dirLength < kEpsilon)
  {
    return false;
  }

  const IgnoredBody ignored(objectManager, ignoreObject);
  const auto& objects = objectManager.getAllObjects();
  const Ray ray{ origin, direction / dirLength, layerMask, includeTriggers };
  RayBest best{ hitObject, hitPoint, hitNormal, hitDistance, finiteReach(maxDistance) };

  for (size_t index = 0; index < objects.size(); ++index)
  {
    castAt(objects[index], index, ray, ignored, best);
  }

  return best.found;
}

void SceneQueries::overlapSphere(ObjectManager& objectManager,
                                 const glm::vec3& center, const float radius, const uint32_t layerMask,
                                 const uuids::uuid& ignoreObject,
                                 std::vector<uuids::uuid>& results, const bool includeTriggers)
{
  if (!isFinite(center) || !std::isfinite(radius))
  {
    overlapSphereBruteForce(objectManager, center, radius, layerMask, ignoreObject, results, includeTriggers);
    return;
  }

  QueryCache& cache = QueryCache::of(objectManager);
  const auto& candidates = cache.nearSphere(center, radius);

  const IgnoredBody ignored(objectManager, ignoreObject);

  for (const auto& candidate : candidates)
  {
    overlapAt(candidate.object->shared_from_this(), center, radius, layerMask, includeTriggers, ignored, results);
  }
}

void SceneQueries::overlapSphereBruteForce(ObjectManager& objectManager,
                                           const glm::vec3& center, const float radius, const uint32_t layerMask,
                                           const uuids::uuid& ignoreObject,
                                           std::vector<uuids::uuid>& results, const bool includeTriggers)
{
  const IgnoredBody ignored(objectManager, ignoreObject);

  for (const auto& object : objectManager.getAllObjects())
  {
    overlapAt(object, center, radius, layerMask, includeTriggers, ignored, results);
  }
}
