#include "ColliderBounds.h"
#include "HullQueries.h"
#include <objects/Object.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace {
  // A shape thinner than this has exact tests that divide by next to nothing, so its box cannot be trusted.
  constexpr float thinnestExtent = 1.0e-3f;
  constexpr float farthestCoordinate = 1.0e7f;

  [[nodiscard]] Bounds around(const glm::vec3& center, const glm::vec3& halfExtents)
  {
    return { center - halfExtents, center + halfExtents };
  }

  // A box or hull flattened by its scale stops being confined to its corners: the planes its ray test clips
  // against can be skipped or coincide. Judged on the scale, since a rotated flat shape has a thick world box.
  [[nodiscard]] bool isFlattened(const glm::vec3& worldScale)
  {
    constexpr float widestAspect = 1.0e4f;
    const glm::vec3 size = abs(worldScale);
    const float least = std::min({ size.x, size.y, size.z });

    // Written so that NaN counts as flat.
    return !(least >= thinnestExtent && least * widestAspect >= std::max({ size.x, size.y, size.z }));
  }

  // Judged on the hull at its scale alone, as turning and moving it changes nothing, and kept until either does.
  [[nodiscard]] bool isHeldByItsVertices(ConvexMeshCollider& hull)
  {
    const glm::vec3 scale = hull.getScale();
    if (const auto& known = hull.getEnclosure(); known && known->scale == scale)
    {
      return known->holds;
    }

    std::vector<glm::vec3> vertices = hull.getHull().vertices;
    for (auto& vertex : vertices)
    {
      vertex *= scale;
    }

    const bool holds = hullQueries::enclosesItsVertices(vertices, hull.getHull().indices);
    hull.setEnclosure({ scale, holds });

    return holds;
  }

  [[nodiscard]] std::optional<Bounds> hullBounds(ConvexMeshCollider& hull)
  {
    if (isFlattened(hull.getScale()) || !isHeldByItsVertices(hull))
    {
      return std::nullopt;
    }

    Bounds bounds;
    for (const auto& vertex : hull.getWorldVertices())
    {
      bounds.min = min(bounds.min, vertex);
      bounds.max = max(bounds.max, vertex);
    }

    return bounds;
  }

  // A flat mesh has no thickness of its own, which the tree would not trust.
  [[nodiscard]] std::optional<Bounds> meshBounds(StaticMeshCollider& collider)
  {
    if (!collider.getMesh() || collider.getMesh()->tree().empty())
    {
      return std::nullopt;
    }

    const BoundingBox& box = collider.getBoundingBox();

    return Bounds{ glm::vec3(box.minX, box.minY, box.minZ) - thinnestExtent,
                   glm::vec3(box.maxX, box.maxY, box.maxZ) + thinnestExtent };
  }

  [[nodiscard]] std::optional<Bounds> boundsOf(Collider& collider)
  {
    switch (collider.getColliderType())
    {
      case ColliderType::sphereCollider:
      {
        auto& sphere = static_cast<SphereCollider&>(collider);
        return around(sphere.getPosition(), glm::vec3(std::abs(sphere.getRadius())));
      }
      case ColliderType::capsuleCollider:
      {
        auto& capsule = static_cast<CapsuleCollider&>(collider);
        const CapsuleSegment segment = capsule.getSegment();
        const glm::vec3 radius(std::abs(capsule.getRadius()));
        return Bounds{ min(segment.start, segment.end) - radius, max(segment.start, segment.end) + radius };
      }
      case ColliderType::boxCollider:
      {
        if (isFlattened(collider.getScale()))
        {
          return std::nullopt;
        }

        const glm::mat4 matrix = boxWorldMatrix(static_cast<BoxCollider&>(collider));
        const glm::vec3 halfExtents =
          abs(glm::vec3(matrix[0])) + abs(glm::vec3(matrix[1])) + abs(glm::vec3(matrix[2]));
        return around(glm::vec3(matrix[3]), halfExtents);
      }
      case ColliderType::convexMeshCollider:
        return hullBounds(static_cast<ConvexMeshCollider&>(collider));
      case ColliderType::cylinderCollider:
      {
        const CylinderSupport& cylinder = static_cast<CylinderCollider&>(collider).getWorldSupport();
        const glm::vec3 halfExtents =
          abs(cylinder.axis) * std::abs(cylinder.halfHeight) + glm::vec3(std::abs(cylinder.radius));
        return around(cylinder.center, halfExtents);
      }
      case ColliderType::staticMeshCollider:
        return meshBounds(static_cast<StaticMeshCollider&>(collider));
      case ColliderType::terrainCollider:
        // Its volume is edited in place, and its raymarch is not confined to a box.
        return std::nullopt;
    }

    return std::nullopt;
  }

  [[nodiscard]] bool isTrustworthy(const Bounds& bounds)
  {
    for (int axis = 0; axis < 3; ++axis)
    {
      // Written so that NaN fails.
      if (!(bounds.min[axis] > -farthestCoordinate && bounds.max[axis] < farthestCoordinate
            && bounds.max[axis] - bounds.min[axis] >= thinnestExtent))
      {
        return false;
      }
    }

    return true;
  }
}

glm::mat4 boxWorldMatrix(BoxCollider& box)
{
  const glm::vec3 position = box.getPosition();
  const glm::vec3 rotation = box.getRotation();
  const glm::vec3 scale = box.getScale();

  return translate(glm::mat4(1.0f), position)
    * rotate(glm::mat4(1.0f), glm::radians(rotation.z), {0, 0, 1})
    * rotate(glm::mat4(1.0f), glm::radians(rotation.y), {0, 1, 0})
    * rotate(glm::mat4(1.0f), glm::radians(rotation.x), {1, 0, 0})
    * glm::scale(glm::mat4(1.0f), scale);
}

std::optional<Bounds> queryBounds(const Object& object)
{
  const auto collider = object.findComponent<Collider>(ComponentType::collider);
  if (!collider || !object.findComponent<Transform>(ComponentType::transform))
  {
    return std::nullopt;
  }

  const auto bounds = boundsOf(*collider);

  return bounds && isTrustworthy(*bounds) ? bounds : std::nullopt;
}
