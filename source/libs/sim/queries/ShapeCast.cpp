#include "ShapeCast.h"
#include "MeshShapeQueries.h"
#include "QueryInternal.h"
#include "TerrainCast.h"
#include "../collisions/NarrowPhase.h"
#include "../collisions/TerrainContact.h"
#include <objects/Object.h>
#include <objects/ObjectJournal.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/Terrain.h>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

namespace queryDetail {
  namespace {
    // Kept under the bounds tree's own padding, so a candidate the tree leaves out is one this would miss too.
    constexpr float clipSlack = 1e-3f;
    // How much of the sweep beyond the stretch where the boxes meet is still cast, to cover rounding.
    constexpr float stretchPad = 0.01f;
    // How far past the touch the probe is put to read the contact.
    constexpr float overshoot = 2e-3f;
    // A contact normal may lean this far along the cast, as a grazing one does.
    constexpr float grazingLean = 0.01f;

    [[nodiscard]] bool boundsMeet(const BoundingBox& a, const BoundingBox& b)
    {
      return a.minX <= b.maxX + clipSlack && b.minX <= a.maxX + clipSlack &&
             a.minY <= b.maxY + clipSlack && b.minY <= a.maxY + clipSlack &&
             a.minZ <= b.maxZ + clipSlack && b.minZ <= a.maxZ + clipSlack;
    }

    // The probe as the mesh queries take a shape.
    [[nodiscard]] meshQueries::Shape meshShape(ShapeProbe& probe)
    {
      probe.moveTo(probe.center());
      meshQueries::Shape shape{ .center = probe.center(), .radius = probe.radius() };
      if (probe.kind() == QueryShape::Kind::box)
      {
        const BoxWorldFrame& frame = static_cast<BoxCollider&>(*probe.collider()).getWorldFrame();
        shape.box = true;
        shape.axes = frame.axes;
        shape.halfExtents = frame.halfExtents;
      }
      else if (probe.kind() == QueryShape::Kind::capsule)
      {
        const auto [start, end] = static_cast<CapsuleCollider&>(*probe.collider()).getSegment();
        shape.spine = 0.5f * (end - start);
      }

      return shape;
    }

    [[nodiscard]] std::optional<ShapeContact> castAtMesh(ShapeProbe& probe, Collider& target, const glm::vec3& dir,
                                                         const float maxDistance)
    {
      const auto hit = meshQueries::castMesh(static_cast<StaticMeshCollider&>(target), meshShape(probe), dir,
                                             maxDistance);

      return hit ? std::optional(ShapeContact{ hit->point, hit->normal, hit->distance }) : std::nullopt;
    }

    // Exact for a sphere against a sphere or capsule: a ray against that shape grown by the radius.
    [[nodiscard]] std::optional<ShapeContact> castRound(const ShapeProbe& probe, Collider& target,
                                                        const glm::vec3& dir, const Span& stretch)
    {
      const glm::vec3 from = probe.center() + dir * stretch.enter;
      const float reach = stretch.exit - stretch.enter;
      float t = 0.0f;
      glm::vec3 normal(0);
      bool hit = false;
      if (target.getColliderType() == ColliderType::sphereCollider)
      {
        auto& sphere = static_cast<SphereCollider&>(target);
        hit = raySphere(from, dir, sphere.getPosition(), sphere.getRadius() + probe.radius(), reach, t, normal);
      }
      else
      {
        auto& capsule = static_cast<CapsuleCollider&>(target);
        hit = rayCapsule(from, dir, capsule.getSegment(), capsule.getRadius() + probe.radius(), reach, t, normal);
      }

      if (!hit)
      {
        return std::nullopt;
      }

      const float distance = stretch.enter + t;

      return ShapeContact{ probe.center() + dir * distance - normal * probe.radius(), normal, distance };
    }

    // The contact of the probe just past the touch, or a stand-in facing straight back when there is none to read.
    [[nodiscard]] ShapeContact touchAt(ShapeProbe& probe, Collider& target, const glm::vec3& dir, const float distance)
    {
      probe.moveTo(probe.center() + dir * (distance + overshoot));
      const auto contact = collisions::findContact(*probe.collider(), target);
      if (contact && glm::dot(contact->normal(), dir) <= grazingLean)
      {
        return { contact->point, contact->normal(), distance };
      }

      probe.moveTo(probe.center() + dir * distance);

      return { probe.collider()->findFurthestPoint(dir), -dir, distance };
    }

    [[nodiscard]] std::optional<ShapeContact> castSupport(ShapeProbe& probe, Collider& target, const glm::vec3& dir,
                                                          const Span& stretch)
    {
      const float length = stretch.exit - stretch.enter;
      probe.moveTo(probe.center() + dir * stretch.enter);
      const auto fraction = collisions::timeOfImpact(*probe.collider(), target, dir * length);
      if (!fraction)
      {
        return std::nullopt;
      }

      return touchAt(probe, target, dir, stretch.enter + *fraction * length);
    }

    [[nodiscard]] std::optional<ShapeContact> castAtCollider(ShapeProbe& probe, Collider& target,
                                                             const glm::vec3& dir, const float maxDistance)
    {
      const BoundingBox& box = target.getBoundingBox();
      const glm::vec3 grow = probe.halfExtents() + clipSlack;
      const auto span = clipRay(probe.center(), dir, maxDistance, glm::vec3(box.minX, box.minY, box.minZ) - grow,
                                glm::vec3(box.maxX, box.maxY, box.maxZ) + grow);
      if (!span)
      {
        return std::nullopt;
      }

      const Span stretch{ std::max(span->enter - stretchPad, 0.0f), std::min(span->exit + stretchPad, maxDistance) };
      const bool round = target.getColliderType() == ColliderType::sphereCollider ||
                         target.getColliderType() == ColliderType::capsuleCollider;

      return probe.kind() == QueryShape::Kind::sphere && round ? castRound(probe, target, dir, stretch)
                                                               : castSupport(probe, target, dir, stretch);
    }
  }

  std::optional<Span> clipRay(const glm::vec3& origin, const glm::vec3& dir, const float maxDistance,
                              const glm::vec3& low, const glm::vec3& high)
  {
    Span span{ 0.0f, maxDistance };
    for (int axis = 0; axis < 3; ++axis)
    {
      if (std::abs(dir[axis]) < 1e-8f)
      {
        if (origin[axis] < low[axis] || origin[axis] > high[axis])
        {
          return std::nullopt;
        }
        continue;
      }

      const float first = (low[axis] - origin[axis]) / dir[axis];
      const float second = (high[axis] - origin[axis]) / dir[axis];
      span.enter = std::max(span.enter, std::min(first, second));
      span.exit = std::min(span.exit, std::max(first, second));
    }

    return span.enter <= span.exit ? std::optional(span) : std::nullopt;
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

  void ShapeProbe::moveTo(const glm::vec3& center)
  {
    const objectJournal::Silence silence;
    m_transform->setPosition(center);
  }

  bool shapeOverlaps(ShapeProbe& probe, const std::shared_ptr<Collider>& collider, const Transform& transform)
  {
    // The same test overlapSphere makes.
    if (probe.kind() == QueryShape::Kind::sphere)
    {
      return sphereOverlapsCollider(collider, transform, probe.center(), probe.radius());
    }

    probe.moveTo(probe.center());
    if (collider->isTerrain())
    {
      const auto terrain = std::dynamic_pointer_cast<Terrain>(collider);
      return terrain && collisions::intersectsTerrain(*probe.collider(), *terrain);
    }

    if (collider->getColliderType() == ColliderType::staticMeshCollider)
    {
      return meshQueries::shapeOverlapsMesh(static_cast<StaticMeshCollider&>(*collider), meshShape(probe));
    }

    return boundsMeet(probe.collider()->getBoundingBox(), collider->getBoundingBox()) &&
           collisions::intersects(*probe.collider(), *collider);
  }

  std::optional<ShapeContact> castShape(ShapeProbe& probe, const std::shared_ptr<Collider>& collider,
                                        const Transform& transform, const glm::vec3& dir, const float maxDistance)
  {
    if (shapeOverlaps(probe, collider, transform))
    {
      return ShapeContact{ probe.center(), -dir, 0.0f };
    }

    if (collider->isTerrain())
    {
      return castAtTerrain(probe, collider, transform, dir, maxDistance);
    }

    if (collider->getColliderType() == ColliderType::staticMeshCollider)
    {
      return castAtMesh(probe, *collider, dir, maxDistance);
    }

    return castAtCollider(probe, *collider, dir, maxDistance);
  }
}
