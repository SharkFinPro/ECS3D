#ifndef COLLISIONFILTERS_H
#define COLLISIONFILTERS_H

#include <objects/Object.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/Terrain.h>
#include <cstdint>
#include <memory>

class RigidBody;

// Which colliders can meet at all, shared by the contact sweep and the test of an unswept move.
namespace collisions {
  // A terrain with collision off or no volume to collide with takes part in no pair.
  [[nodiscard]] inline bool isInert(const Collider& collider)
  {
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
}

#endif //COLLISIONFILTERS_H
