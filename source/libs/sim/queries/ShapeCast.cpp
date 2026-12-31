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
#include <terrain/TerrainSampling.h>
#include <terrain/TerrainTypes.h>
#include <terrain/TerrainVolume.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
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

    // The march over terrain near the shape steps between these many voxels, by the shape's thinnest half extent.
    constexpr float finestStepVoxels = 0.125f;
    constexpr float widestStepVoxels = 0.25f;
    constexpr int maxTerrainSteps = 16384;
    constexpr float touchTolerance = 1e-3f;
    constexpr int maxBisections = 24;
    // Short of a voxel, so the contacts are read where the probe stands rather than traced ahead.
    constexpr float contactReach = 0.1f;

    struct Span {
      float enter;
      float exit;
    };

    // The stretch of the ray, up to maxDistance, inside the box.
    [[nodiscard]] std::optional<Span> clipRay(const glm::vec3& origin, const glm::vec3& dir, const float maxDistance,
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

    [[nodiscard]] bool boundsMeet(const BoundingBox& a, const BoundingBox& b)
    {
      return a.minX <= b.maxX + clipSlack && b.minX <= a.maxX + clipSlack &&
             a.minY <= b.maxY + clipSlack && b.minY <= a.maxY + clipSlack &&
             a.minZ <= b.maxZ + clipSlack && b.minZ <= a.maxZ + clipSlack;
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

    // The stretch of the cast along which the probe can be near any of the terrain's ground.
    [[nodiscard]] std::optional<Span> groundSpan(const ShapeProbe& probe, const terrain::TerrainVolume& volume,
                                                 const Transform& transform, const glm::vec3& dir,
                                                 const float maxDistance)
    {
      const float chunkLength = static_cast<float>(terrain::chunkSize) * volume.voxelSize();
      glm::vec3 low(std::numeric_limits<float>::max());
      glm::vec3 high(std::numeric_limits<float>::lowest());
      for (const auto& [coord, chunk] : volume.chunks())
      {
        if (chunk && !chunk->isAir())
        {
          const glm::vec3 corner = glm::vec3(coord.x, coord.y, coord.z) * chunkLength;
          low = glm::min(low, corner);
          high = glm::max(high, corner + chunkLength);
        }
      }

      if (!(low.x <= high.x))
      {
        return std::nullopt;
      }

      const float grow = glm::length(probe.halfExtents()) + volume.voxelSize();
      const glm::quat inverse = glm::inverse(transform.getOrientation());

      return clipRay(inverse * (probe.center() - transform.getPosition()), inverse * dir, maxDistance, low - grow,
                     high + grow);
    }

    // The terrain under the probe's march, in its own space.
    struct March {
      terrain::Sampler sampler;
      glm::vec3 origin;
      glm::vec3 dir;
      float voxelSize;
      // Of the sphere around the probe.
      float reach;
      float fineStep;

      // How far the shape can go from distance along without meeting ground. The field saturates at its band, and
      // overshoots in a crease, so the raw reading caps the metric one.
      [[nodiscard]] float clearance(const float distance)
      {
        const glm::vec3 at = origin + dir * distance;

        return std::min(sampler.metricDistance(at), sampler.distance(at) * voxelSize) - reach;
      }
    };

    [[nodiscard]] March marchOver(const ShapeProbe& probe, const terrain::TerrainVolume& volume,
                                  const Transform& transform, const glm::vec3& dir)
    {
      const glm::quat inverse = glm::inverse(transform.getOrientation());
      const glm::vec3& half = probe.halfExtents();
      const bool sphere = probe.kind() == QueryShape::Kind::sphere;
      const float voxelSize = volume.voxelSize();

      return { terrain::Sampler(volume), inverse * (probe.center() - transform.getPosition()), inverse * dir, voxelSize,
               sphere ? probe.radius() : glm::length(half),
               std::clamp(std::min({ half.x, half.y, half.z }), finestStepVoxels * voxelSize,
                          widestStepVoxels * voxelSize) };
    }

    [[nodiscard]] bool overlapsAlong(ShapeProbe& probe, const std::shared_ptr<Collider>& collider,
                                     const Transform& transform, const glm::vec3& dir, const float distance)
    {
      if (probe.kind() == QueryShape::Kind::sphere)
      {
        return sphereOverlapsCollider(collider, transform, probe.center() + dir * distance, probe.radius());
      }

      probe.moveTo(probe.center() + dir * distance);

      return collisions::intersectsTerrain(*probe.collider(), static_cast<Terrain&>(*collider));
    }

    // The first overlapping distance between one that is clear and one that is not.
    [[nodiscard]] float bisectTouch(ShapeProbe& probe, const std::shared_ptr<Collider>& collider,
                                    const Transform& transform, const glm::vec3& dir, float clear, float touching)
    {
      for (int i = 0; i < maxBisections && touching - clear > touchTolerance; ++i)
      {
        const float middle = 0.5f * (clear + touching);
        (overlapsAlong(probe, collider, transform, dir, middle) ? touching : clear) = middle;
      }

      return touching;
    }

    // A sphere reads the field's gradient at its center; other shapes take the terrain contact that faces the cast
    // most.
    [[nodiscard]] ShapeContact terrainTouch(ShapeProbe& probe, Terrain& terrain, March& march,
                                            const Transform& transform, const glm::vec3& dir, const float distance)
    {
      probe.moveTo(probe.center() + dir * distance);
      ShapeContact touch{ probe.collider()->findFurthestPoint(dir), -dir, distance };
      if (probe.kind() == QueryShape::Kind::sphere)
      {
        const glm::vec3 gradient = march.sampler.gradient(march.origin + march.dir * distance);
        const glm::vec3 normal = transform.getOrientation() * gradient;
        if (const float length = glm::length(normal); length > 0.0f && glm::dot(normal, dir) <= 0.0f)
        {
          touch.normal = normal / length;
          touch.point = probe.center() + dir * distance - touch.normal * probe.radius();
        }

        return touch;
      }

      float facing = 0.0f;
      for (const auto& contact : collisions::findTerrainContacts(*probe.collider(), terrain, dir * contactReach))
      {
        if (const float closing = -glm::dot(dir, contact.normal()); closing > facing)
        {
          facing = closing;
          touch.point = contact.point;
          touch.normal = contact.normal();
        }
      }

      return touch;
    }

    // Terrain has no surface to sweep against, so the shape is walked along the cast, skipping what the distance field
    // shows to be air, and the first step found inside the ground is bisected. It asks what an overlap asks.
    [[nodiscard]] std::optional<ShapeContact> castAtTerrain(ShapeProbe& probe,
                                                            const std::shared_ptr<Collider>& collider,
                                                            const Transform& transform, const glm::vec3& dir,
                                                            const float maxDistance)
    {
      auto& terrain = static_cast<Terrain&>(*collider);
      const auto volume = terrain.volume();
      if (!volume || !terrain.getCollisionEnabled())
      {
        return std::nullopt;
      }

      const auto span = groundSpan(probe, *volume, transform, dir, maxDistance);
      if (!span)
      {
        return std::nullopt;
      }

      March march = marchOver(probe, *volume, transform, dir);
      float at = span->enter;
      for (int step = 0; step < maxTerrainSteps; ++step)
      {
        const float clearance = march.clearance(at);
        const float next = std::min(at + std::max(clearance, march.fineStep), span->exit);
        if (clearance < march.fineStep && overlapsAlong(probe, collider, transform, dir, next))
        {
          const float touching = bisectTouch(probe, collider, transform, dir, at, next);

          return terrainTouch(probe, terrain, march, transform, dir, touching);
        }

        if (!(next < span->exit))
        {
          break;
        }
        at = next;
      }

      return std::nullopt;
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

    return castAtCollider(probe, *collider, dir, maxDistance);
  }
}
