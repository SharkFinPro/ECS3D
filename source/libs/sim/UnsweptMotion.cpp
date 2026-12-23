#include "UnsweptMotion.h"
#include "CollisionFilters.h"
#include "PhysicsSystem.h"
#include "collisions/FaceManifold.h"
#include "collisions/NarrowPhase.h"
#include "collisions/TerrainContact.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/RigidBody.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/Terrain.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace {
  struct BodyCollider {
    std::shared_ptr<Object> object;
    std::shared_ptr<Collider> collider;
  };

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

  // The solid colliders body moves: those of its own object and of the descendants without a body of their own.
  void gatherColliders(const std::shared_ptr<Object>& object, const RigidBody& body, std::vector<BodyCollider>& found)
  {
    if (PhysicsSystem::simulatedBodyOf(*object).get() != &body)
    {
      return;
    }

    if (auto collider = solidColliderOf(*object))
    {
      found.push_back({ object, std::move(collider) });
    }

    for (const auto& child : object->getChildren())
    {
      gatherColliders(child, body, found);
    }
  }

  bool longerThanHalfExtent(Collider& collider, const float length)
  {
    const auto& box = collider.getBoundingBox();

    return length > 0.5f * std::min({ box.maxX - box.minX, box.maxY - box.minY, box.maxZ - box.minZ });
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

  // Whether the move goes into the contact rather than along it, as it does over a floor the body rests on. The
  // absolute value, since the shortest way out of something thin can point on along the move.
  bool goesInto(const collisions::Contact& contact, const glm::vec3& displacement)
  {
    return std::fabs(glm::dot(contact.normal(), displacement)) > collisions::contactMargin;
  }

  bool meets(Collider& moving, Collider& other, const glm::vec3& displacement)
  {
    if (!collisions::layersCollide(moving.getLayer(), moving.getMask(), other.getLayer(), other.getMask()) ||
        !sweptBoundsOverlap(moving, other, displacement))
    {
      return false;
    }

    if (other.isTerrain())
    {
      const auto probe = collisions::probeTerrain(moving, static_cast<Terrain&>(other), displacement);

      return std::ranges::any_of(probe.contacts, [&displacement](const collisions::Contact& contact)
      {
        return goesInto(contact, displacement);
      });
    }

    if (!collisions::approaches(moving, other, displacement))
    {
      return false;
    }

    const auto contact = collisions::findContact(moving, other, displacement);

    return contact && goesInto(*contact, displacement);
  }

  bool meetsAny(const std::shared_ptr<Object>& object, const RigidBody& body,
                const std::vector<BodyCollider>& moving, const glm::vec3& displacement)
  {
    const auto other = solidColliderOf(*object);
    if (!other)
    {
      return false;
    }

    const auto otherBody = PhysicsSystem::simulatedBodyOf(*object);

    return std::ranges::any_of(moving, [&](const BodyCollider& mine)
    {
      return !collisions::partOfSameAssembly(mine.object, &body, object, otherBody.get()) &&
             meets(*mine.collider, *other, displacement);
    });
  }
}

bool unsweptMoveMeets(const ObjectManager& objectManager, const RigidBody& body, const glm::vec3& displacement)
{
  std::vector<BodyCollider> moving;
  gatherColliders(body.getOwner()->shared_from_this(), body, moving);

  const float length = glm::length(displacement);
  const bool couldPass = std::ranges::any_of(moving, [length](const BodyCollider& mine)
  {
    return longerThanHalfExtent(*mine.collider, length);
  });

  return couldPass && std::ranges::any_of(objectManager.getAllObjects(), [&](const std::shared_ptr<Object>& object)
  {
    return meetsAny(object, body, moving, displacement);
  });
}
