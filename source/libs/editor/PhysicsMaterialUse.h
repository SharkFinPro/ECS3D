#ifndef PHYSICSMATERIALUSE_H
#define PHYSICSMATERIALUSE_H

#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/components/collisions/Collider.h>
#include <uuid.h>

// When the inspector may say a physics material is in effect. A deleted material leaves its uuid behind, and the
// values it replaced apply again.
namespace physicsMaterialUse {
  [[nodiscard]] inline bool applies(const AssetRegistry* registry, const uuids::uuid& material)
  {
    return registry && registry->getByUUIDOfType(material, AssetType::PhysicsMaterial);
  }

  // Only the object's own collider: an enclosing object's collider does not use this object's body.
  [[nodiscard]] inline bool onOwnCollider(const AssetRegistry* registry, const Object& object)
  {
    const auto& components = object.getComponents();
    const auto found = components.find(ComponentType::collider);

    return found != components.end() &&
           applies(registry, static_cast<const Collider&>(*found->second).getMaterial());
  }
}

#endif //PHYSICSMATERIALUSE_H
