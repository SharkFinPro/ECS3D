#include "ObjectIcon.h"
#include <objects/Object.h>
#include <objects/components/Component.h>

namespace {
  gc::SecIcon colliderIcon(const ComponentType subType, const bool hasRigidBody)
  {
    switch (subType)
    {
    case ComponentType::SubComponentType_sphereCollider:
      return gc::SecIcon::sphere;
    case ComponentType::SubComponentType_capsuleCollider:
    case ComponentType::SubComponentType_cylinderCollider:
    case ComponentType::SubComponentType_terrain:
      return gc::SecIcon::collider;
    case ComponentType::SubComponentType_convexMeshCollider:
    case ComponentType::SubComponentType_staticMeshCollider:
      return gc::SecIcon::model;
    default:
      return hasRigidBody ? gc::SecIcon::rigidblock : gc::SecIcon::block;
    }
  }
}

gc::SecIcon iconForObject(const Object& object)
{
  const auto& components = object.getComponents();

  if (components.contains(ComponentType::lightRenderer))
  {
    return gc::SecIcon::light;
  }

  if (const auto collider = components.find(ComponentType::collider); collider != components.end())
  {
    return colliderIcon(collider->second->getSubType(), components.contains(ComponentType::rigidBody));
  }

  if (components.contains(ComponentType::modelRenderer))
  {
    return gc::SecIcon::model;
  }

  return gc::SecIcon::block;
}
