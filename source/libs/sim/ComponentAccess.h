#ifndef COMPONENTACCESS_H
#define COMPONENTACCESS_H

#include <objects/Object.h>
#include <objects/components/Component.h>
#include <objects/components/RigidBody.h>

// Raw-pointer component lookups for the physics hot paths, valid while the object holding the component lives.
// own reads the component map directly with no class check, so T must be the class the ComponentType names.
namespace componentAccess {
  template <typename T>
  [[nodiscard]] T* own(const Object& object, const ComponentType type)
  {
    const auto& components = object.getComponents();
    const auto found = components.find(type);

    return found == components.end() ? nullptr : static_cast<T*>(found->second.get());
  }

  // The rigid body on the object or, as Object::getComponent does, on the nearest ancestor that has one.
  [[nodiscard]] inline RigidBody* bodyOf(const Object& object)
  {
    return object.findComponent<RigidBody>(ComponentType::rigidBody);
  }
}

#endif //COMPONENTACCESS_H
