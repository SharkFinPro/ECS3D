#ifndef COLLISIONFILTERS_H
#define COLLISIONFILTERS_H

#include "PhysicsSystem.h"
#include <objects/Object.h>
#include <objects/components/HingeJoint.h>
#include <objects/components/RigidBody.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/Terrain.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

// Which colliders can meet at all, shared by the contact sweep and the test of an unswept move.
namespace collisions {
  // A terrain with collision off or no volume to collide with takes part in no pair, and neither does a static mesh
  // collider with no mesh.
  [[nodiscard]] inline bool isInert(const Collider& collider)
  {
    if (collider.getColliderType() == ColliderType::staticMeshCollider)
    {
      return static_cast<const StaticMeshCollider&>(collider).getMesh() == nullptr;
    }

    if (!collider.isTerrain())
    {
      return false;
    }

    const auto& terrain = static_cast<const Terrain&>(collider);

    return !terrain.getCollisionEnabled() || terrain.volume() == nullptr;
  }

  // True only if each collider's mask includes the other's layer. Layers are 0-31, so the shifts stay in range.
  [[nodiscard]] inline bool layersCollide(const uint32_t layer, const uint32_t mask, const uint32_t otherLayer,
                                          const uint32_t otherMask)
  {
    return (mask & (1u << otherLayer)) != 0u && (otherMask & (1u << layer)) != 0u;
  }

  // Whether contacts and forces move the body. Static geometry has none, and a kinematic body counts as static
  // geometry that has a velocity.
  [[nodiscard]] inline bool isDynamic(const RigidBody* body)
  {
    return body && !body->isKinematic();
  }

  // How far the body moves its colliders in the tick the solve is for.
  [[nodiscard]] inline glm::vec3 motionOf(const RigidBody* body)
  {
    if (!body)
    {
      return glm::vec3(0);
    }

    if (body->isKinematic())
    {
      return body->getKinematicStep() ? body->getKinematicStep()->motion : glm::vec3(0);
    }

    return body->getVelocity();
  }

  // Whether something about the body can change what it touches: a dynamic body not asleep, or a kinematic one on
  // the move.
  [[nodiscard]] inline bool isAwake(const RigidBody* body)
  {
    return isDynamic(body) ? !body->isAsleep() : body && body->isMovingKinematic();
  }

  // Colliders that belong to one body never touch each other: they move together, and a response between
  // them would push the body against itself. Static colliders (no body) are not one assembly.
  [[nodiscard]] inline bool partOfSameAssembly(const std::shared_ptr<Object>& object, const RigidBody* body,
                                               const std::shared_ptr<Object>& other, const RigidBody* otherBody)
  {
    if (object == other || (body && body == otherBody))
    {
      return true;
    }

    return object->isAncestorOf(other) || other->isAncestorOf(object);
  }

  // What a hinge names a side by: its rigid body, or for static geometry the object itself.
  [[nodiscard]] inline const void* jointKeyOf(const std::shared_ptr<RigidBody>& body,
                                              const std::shared_ptr<Object>& object)
  {
    return body ? static_cast<const void*>(body.get()) : static_cast<const void*>(object.get());
  }

  [[nodiscard]] inline std::pair<const void*, const void*> orderedKeys(const void* a, const void* b)
  {
    return std::less<const void*>{}(b, a) ? std::pair{ b, a } : std::pair{ a, b };
  }

  // What a hinge ties its owner to; connected and otherBody are null for the world.
  struct HingeSides {
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<Object> connected;
    std::shared_ptr<RigidBody> otherBody;
  };

  [[nodiscard]] inline bool hasTransform(const Object& object)
  {
    return object.getComponents().contains(ComponentType::transform);
  }

  // A rigid body whose owner has no Transform has nowhere to be, so a hinge to it holds nothing.
  [[nodiscard]] inline bool isPlaced(const std::shared_ptr<RigidBody>& body)
  {
    return !body || (body->getOwner() && hasTransform(*body->getOwner()));
  }

  // Empty when the hinge has nothing to hold. lookUp finds the connected object by its uuid.
  template <typename LookUp>
  [[nodiscard]] std::optional<HingeSides> hingeSides(const std::shared_ptr<Object>& owner, const HingeJoint& joint,
                                                     const LookUp& lookUp)
  {
    if (!hasTransform(*owner))
    {
      return std::nullopt;
    }

    HingeSides sides;
    sides.body = PhysicsSystem::simulatedBodyOf(*owner);

    if (const auto connectedId = joint.getConnectedObject(); !connectedId.is_nil())
    {
      sides.connected = lookUp(connectedId);
      if (!sides.connected)
      {
        return std::nullopt;
      }

      sides.otherBody = PhysicsSystem::simulatedBodyOf(*sides.connected);

      // Static geometry is held to by its own frame, so it has to have one.
      if (!sides.otherBody && !hasTransform(*sides.connected))
      {
        return std::nullopt;
      }
    }

    if ((sides.body && sides.body == sides.otherBody) || (!sides.body && !sides.otherBody) || !isPlaced(sides.body) ||
        !isPlaced(sides.otherBody))
    {
      return std::nullopt;
    }

    return sides;
  }
}

#endif //COLLISIONFILTERS_H
