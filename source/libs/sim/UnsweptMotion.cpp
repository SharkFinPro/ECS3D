#include "UnsweptMotion.h"
#include "CollisionFilters.h"
#include "PhysicsSystem.h"
#include "collisions/FaceManifold.h"
#include "collisions/NarrowPhase.h"
#include "collisions/StaticSurface.h"
#include "ComponentAccess.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/HingeJoint.h>
#include <objects/components/RigidBody.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {
  // The object's own collider when it can stop or be stopped, else null.
  std::shared_ptr<Collider> solidColliderOf(const Object& object)
  {
    auto collider = object.getComponent<Collider>(ComponentType::collider);
    if (!collider || !object.getComponents().contains(ComponentType::transform) || collider->isTrigger() ||
        collisions::isInert(*collider))
    {
      return nullptr;
    }

    return collider;
  }

  // The radius of a ball about the middle of the hull's vertices that fits inside it, at most its half thickness.
  float hullInradius(ConvexMeshCollider& collider)
  {
    const auto& vertices = collider.getWorldVertices();
    const auto& indices = collider.getHull().indices;

    glm::vec3 middle(0);
    for (const auto& vertex : vertices)
    {
      middle += vertex / static_cast<float>(vertices.size());
    }

    float inradius = std::numeric_limits<float>::max();
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
      const auto& corner = vertices[indices[i]];
      const auto normal = glm::cross(vertices[indices[i + 1]] - corner, vertices[indices[i + 2]] - corner);
      if (const float length = glm::length(normal); length > 0.0f)
      {
        inradius = std::min(inradius, std::fabs(glm::dot(middle - corner, normal)) / length);
      }
    }

    return inradius;
  }

  // The smallest half thickness of the shape in world units, or a lower bound of it, however the shape is turned.
  float halfThicknessOf(Collider& collider)
  {
    switch (collider.getColliderType())
    {
      case ColliderType::sphereCollider:
        return static_cast<SphereCollider&>(collider).getRadius();
      case ColliderType::capsuleCollider:
        return static_cast<CapsuleCollider&>(collider).getRadius();
      case ColliderType::cylinderCollider:
      {
        auto& cylinder = static_cast<CylinderCollider&>(collider);

        return std::min(cylinder.getRadius(), cylinder.getHalfHeight());
      }
      case ColliderType::boxCollider:
      {
        const auto& extents = static_cast<BoxCollider&>(collider).getWorldFrame().halfExtents;

        return std::ranges::min(extents);
      }
      case ColliderType::convexMeshCollider:
        return hullInradius(static_cast<ConvexMeshCollider&>(collider));
      default:
        return 0.0f;
    }
  }

  // The solid colliders the body moves are those whose simulated body it is.
  std::vector<std::pair<std::shared_ptr<Object>, std::shared_ptr<Collider>>> solidCollidersOf(const RigidBody& body)
  {
    std::vector<std::pair<std::shared_ptr<Object>, std::shared_ptr<Collider>>> solids;
    std::vector<std::shared_ptr<Object>> pending{ body.getOwner()->shared_from_this() };
    while (!pending.empty())
    {
      const auto object = std::move(pending.back());
      pending.pop_back();
      if (PhysicsSystem::simulatedBodyOf(*object).get() != &body)
      {
        continue;
      }

      if (auto collider = solidColliderOf(*object))
      {
        solids.emplace_back(object, std::move(collider));
      }

      pending.insert(pending.end(), object->getChildren().begin(), object->getChildren().end());
    }

    return solids;
  }

  bool sweptBoundsOverlap(Collider& moving, Collider& other, const glm::vec3& displacement)
  {
    const auto& a = moving.getBoundingBox();
    const auto& b = other.getBoundingBox();
    const auto low = glm::min(displacement, glm::vec3(0));
    const auto high = glm::max(displacement, glm::vec3(0));

    return a.minX + low.x <= b.maxX && a.maxX + high.x >= b.minX && a.minY + low.y <= b.maxY &&
           a.maxY + high.y >= b.minY && a.minZ + low.z <= b.maxZ && a.maxZ + high.z >= b.minZ;
  }

  bool couldMeet(Collider& moving, Collider& other, const glm::vec3& displacement)
  {
    return collisions::layersCollide(moving.getLayer(), moving.getMask(), other.getLayer(), other.getMask()) &&
           sweptBoundsOverlap(moving, other, displacement);
  }

  // How far the move goes into the contact, negative when it leaves along the normal.
  float depthInto(const collisions::Contact& contact, const glm::vec3& displacement)
  {
    return -glm::dot(contact.normal(), displacement);
  }

  bool goesInto(Collider& moving, Collider& other, const glm::vec3& displacement)
  {
    if (other.isStaticSurface())
    {
      // The move is yet to be made, so nothing brought the collider where it is.
      const auto probe = collisions::probeSurface(moving, other, displacement, glm::vec3(0));

      // A static mesh also reports what is near but not on the way, so the move has to cross the gap first.
      const bool mesh = !other.isTerrain();

      return std::ranges::any_of(probe.contacts, [&displacement, mesh](const collisions::Contact& contact)
      {
        const float gap = mesh ? std::max(-contact.overlap(), 0.0f) : 0.0f;

        return depthInto(contact, displacement) - gap > collisions::contactMargin;
      });
    }

    if (!collisions::approaches(moving, other, displacement))
    {
      return false;
    }

    const auto contact = collisions::findContact(moving, other, displacement);
    if (!contact)
    {
      return false;
    }

    // The shortest way out of a sweep through something thin can be on along the move. From a pair that already
    // touches, such a normal only says the move leaves it.
    const float into = depthInto(*contact, displacement);

    return into > collisions::contactMargin ||
           (into < -collisions::contactMargin && !collisions::intersects(moving, other));
  }
}

float halfThicknessOf(const RigidBody& body)
{
  float thickest = 0.0f;
  for (const auto& [object, collider] : solidCollidersOf(body))
  {
    thickest = std::max(thickest, halfThicknessOf(*collider));
  }

  return thickest;
}

UnsweptMoveTest::UnsweptMoveTest(const ObjectManager& objectManager)
  : m_objectManager(objectManager)
{}

const UnsweptMoveTest::Scene& UnsweptMoveTest::scene()
{
  if (m_scene)
  {
    return *m_scene;
  }

  auto& scene = m_scene.emplace();
  const auto lookUp = [this](const uuids::uuid& id)
  {
    return m_objectManager.getObjectByUUID(id);
  };

  for (const auto& object : m_objectManager.getAllObjects())
  {
    if (auto collider = solidColliderOf(*object))
    {
      scene.solids.push_back({ object, std::move(collider) });
    }

    const auto* joint = componentAccess::own<HingeJoint>(*object, ComponentType::hingeJoint);
    if (!joint || joint->getCollideConnected())
    {
      continue;
    }

    if (const auto sides = collisions::hingeSides(object, *joint, lookUp); sides && sides->connected)
    {
      scene.jointed.push_back(collisions::orderedKeys(collisions::jointKeyOf(sides->body, object),
                                                      collisions::jointKeyOf(sides->otherBody, sides->connected)));
    }
  }

  return scene;
}

bool UnsweptMoveTest::meetsSolid(const SolidCollider& other, const RigidBody& body,
                                 const std::vector<SolidCollider>& moving, const glm::vec3& displacement)
{
  return std::ranges::any_of(moving, [&](const SolidCollider& mine)
  {
    if (!couldMeet(*mine.collider, *other.collider, displacement))
    {
      return false;
    }

    const auto otherBody = PhysicsSystem::simulatedBodyOf(*other.object);
    const auto keys = collisions::orderedKeys(&body, collisions::jointKeyOf(otherBody, other.object));

    return !collisions::partOfSameAssembly(mine.object, &body, other.object, otherBody.get()) &&
           std::ranges::find(scene().jointed, keys) == scene().jointed.end() &&
           goesInto(*mine.collider, *other.collider, displacement);
  });
}

bool UnsweptMoveTest::meets(const RigidBody& body, const glm::vec3& displacement)
{
  std::vector<SolidCollider> moving;
  for (auto& [object, collider] : solidCollidersOf(body))
  {
    moving.push_back({ object, std::move(collider) });
  }

  const float length = glm::length(displacement);
  const bool couldPass = std::ranges::any_of(moving, [length](const SolidCollider& mine)
  {
    return length > halfThicknessOf(*mine.collider);
  });

  return couldPass && std::ranges::any_of(scene().solids, [&](const SolidCollider& other)
  {
    return meetsSolid(other, body, moving, displacement);
  });
}
