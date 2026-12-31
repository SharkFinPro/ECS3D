#include "ShapeCast.h"
#include "QueryInternal.h"
#include "../collisions/NarrowPhase.h"
#include "../collisions/TerrainContact.h"
#include <objects/Object.h>
#include <objects/ObjectJournal.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/Terrain.h>
#include <glm/geometric.hpp>

namespace queryDetail {
  namespace {
    // Kept under the bounds tree's own padding, so a candidate the tree leaves out is one this would miss too.
    constexpr float clipSlack = 1e-3f;

    [[nodiscard]] bool boundsMeet(const BoundingBox& a, const BoundingBox& b)
    {
      return a.minX <= b.maxX + clipSlack && b.minX <= a.maxX + clipSlack &&
             a.minY <= b.maxY + clipSlack && b.minY <= a.maxY + clipSlack &&
             a.minZ <= b.maxZ + clipSlack && b.minZ <= a.maxZ + clipSlack;
    }
  }

  ShapeProbe::ShapeProbe(const QueryShape::Kind kind)
    : m_kind(kind)
  {
    const objectJournal::Silence silence;
    m_object = std::make_shared<Object>("Query shape");
    if (kind == QueryShape::Kind::box)
    {
      m_collider = std::make_shared<BoxCollider>();
    }
    else if (kind == QueryShape::Kind::capsule)
    {
      m_collider = std::make_shared<CapsuleCollider>();
    }
    else
    {
      m_collider = std::make_shared<SphereCollider>();
    }

    m_object->addComponent(m_collider);
    m_transform = m_object->getComponent<Transform>(ComponentType::transform);
  }

  ShapeProbe& ShapeProbe::of(const QueryShape& shape)
  {
    thread_local ShapeProbe sphere(QueryShape::Kind::sphere);
    thread_local ShapeProbe box(QueryShape::Kind::box);
    thread_local ShapeProbe capsule(QueryShape::Kind::capsule);

    ShapeProbe& probe = shape.kind == QueryShape::Kind::box ? box
      : shape.kind == QueryShape::Kind::capsule ? capsule : sphere;
    probe.shape(shape);

    return probe;
  }

  void ShapeProbe::shape(const QueryShape& shape)
  {
    const objectJournal::Silence silence;
    m_radius = shape.radius;
    if (m_kind == QueryShape::Kind::box)
    {
      m_transform->setScale(shape.halfExtents);
      m_transform->setRotation(shape.rotation);
    }
    else if (m_kind == QueryShape::Kind::capsule)
    {
      auto& capsule = static_cast<CapsuleCollider&>(*m_collider);
      capsule.setRadius(shape.radius);
      capsule.setHeight(2.0f * shape.halfHeight);
      m_transform->setRotation(shape.rotation);
    }
    else
    {
      static_cast<SphereCollider&>(*m_collider).setRadius(shape.radius);
    }

    m_center = shape.center;
    m_transform->setPosition(shape.center);
    const BoundingBox& box = m_collider->getBoundingBox();
    m_halfExtents = 0.5f * glm::vec3(box.maxX - box.minX, box.maxY - box.minY, box.maxZ - box.minZ);
  }

  bool shapeOverlaps(ShapeProbe& probe, const std::shared_ptr<Collider>& collider, const Transform& transform)
  {
    // The same test overlapSphere makes.
    if (probe.kind() == QueryShape::Kind::sphere)
    {
      return sphereOverlapsCollider(collider, transform, probe.center(), probe.radius());
    }

    if (collider->isTerrain())
    {
      const auto terrain = std::dynamic_pointer_cast<Terrain>(collider);
      return terrain && collisions::intersectsTerrain(*probe.collider(), *terrain);
    }

    // A static mesh has no box or capsule overlap yet, and its support is only its bounds'.
    if (collider->getColliderType() == ColliderType::staticMeshCollider)
    {
      return false;
    }

    return boundsMeet(probe.collider()->getBoundingBox(), collider->getBoundingBox()) &&
           collisions::intersects(*probe.collider(), *collider);
  }
}
