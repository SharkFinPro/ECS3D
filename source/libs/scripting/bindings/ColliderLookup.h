#ifndef COLLIDERLOOKUP_H
#define COLLIDERLOOKUP_H

#include "BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/collisions/Collider.h>
#include <memory>
#include <string>

// What the collider binding sources share.
namespace colliderLookup {
  // Also hands back the parsed object uuid, so a setter that needs to record a replicated edit doesn't
  // have to re-parse the string it just resolved.
  inline std::shared_ptr<Collider> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    if (!parsed.has_value())
    {
      return nullptr;
    }

    const auto object = objectManager->getObjectByUUID(parsed.value());
    if (!object)
    {
      return nullptr;
    }

    const auto collider = object->getComponent<Collider>(ComponentType::collider);
    if (collider && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return collider;
  }

  // Applies a setter to a capsule, cylinder or static mesh and replicates the edit only when the stored value changed: the
  // setters drop non-finite input and clamp negatives, so the requested value says nothing about what was kept.
  template <typename Shape, typename Getter, typename Setter>
  bool editShape(const std::shared_ptr<Shape>& shape, const uuids::uuid& objectUUID, Getter getter, Setter setter)
  {
    if (!shape)
    {
      return false;
    }

    const auto before = getter(*shape);
    setter(*shape);

    if (getter(*shape) != before)
    {
      BindingContext::recordComponentEdit(objectUUID, shape);
    }

    return true;
  }
}

#endif //COLLIDERLOOKUP_H
