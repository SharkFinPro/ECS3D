#ifndef RENDERCOMPONENTS_H
#define RENDERCOMPONENTS_H

#include <objects/Object.h>
#include <objects/components/Animator.h>
#include <objects/components/Component.h>
#include <objects/components/Environment.h>
#include <objects/components/LightRenderer.h>
#include <objects/components/ModelRenderer.h>
#include <objects/components/ParticleEmitter.h>
#include <objects/components/PostProcessing.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/Terrain.h>
#include "ScenePreviewOverlay.h"
#include <cstdint>

// Non-owning pointers, valid only while the object's components are unchanged. RenderSceneCache holds them until
// structureRevision or componentRevision moves.
struct RenderComponents {
  Transform* transform = nullptr;
  ModelRenderer* modelRenderer = nullptr;
  Animator* animator = nullptr;
  LightRenderer* lightRenderer = nullptr;
  ParticleEmitter* particleEmitter = nullptr;
  Environment* environment = nullptr;
  PostProcessing* postProcessing = nullptr;
  BoxCollider* box = nullptr;
  SphereCollider* sphere = nullptr;
  CapsuleCollider* capsule = nullptr;
  CylinderCollider* cylinder = nullptr;
  ConvexMeshCollider* convexMesh = nullptr;
  StaticMeshCollider* staticMesh = nullptr;
  Terrain* terrain = nullptr;
  bool previewedTransform = false;

  // What TransformPushGate compares. The top bit keeps a previewed pose apart from the authored one even where a
  // newer parent stamp gives both the same world update id. Needs a transform.
  [[nodiscard]] uint64_t transformPushID() const
  {
    constexpr uint64_t previewBit = uint64_t{1} << 63;

    return transform->getWorldUpdateID() | (previewedTransform ? previewBit : 0);
  }
};

template <typename T>
[[nodiscard]] bool outlineAsked(const T* collider)
{
  return collider && collider->getRenderCollider();
}

// Whether a collider of the object is outlined. A static mesh is also outlined while its object is highlighted: it is
// often the only thing showing where the object's solid surface is.
[[nodiscard]] inline bool rendersCollider(const RenderComponents& components, const bool highlighted)
{
  return outlineAsked(components.box) || outlineAsked(components.sphere) || outlineAsked(components.capsule) ||
         outlineAsked(components.cylinder) || outlineAsked(components.convexMesh) ||
         outlineAsked(components.staticMesh) || (highlighted && components.staticMesh);
}

// Puts a previewed component in place of the object's own one; never adds one the object lacks. The component is
// owned by the live object from here on, so a parented transform composes with its parent.
template <typename T>
bool substitutePreviewed(T*& slot, Component& previewed, const Object& owner)
{
  if (!slot)
  {
    return false;
  }

  previewed.setOwner(const_cast<Object*>(&owner));
  slot = static_cast<T*>(&previewed);

  return true;
}

// Colliders are left authored: their outlines stay at the authored pose, and a previewed terrain has no volume.
inline void applyPreview(const Object& object, const ScenePreviewOverlay& overlay, RenderComponents& found)
{
  const auto* previewed = overlay.find(object.getUUID());

  if (!previewed)
  {
    return;
  }

  for (const auto& component : *previewed)
  {
    switch (component->getType())
    {
      case ComponentType::transform:
        found.previewedTransform = substitutePreviewed(found.transform, *component, object);
        break;
      case ComponentType::modelRenderer:
        substitutePreviewed(found.modelRenderer, *component, object);
        break;
      case ComponentType::animator:
        substitutePreviewed(found.animator, *component, object);
        break;
      case ComponentType::lightRenderer:
        substitutePreviewed(found.lightRenderer, *component, object);
        break;
      case ComponentType::particleEmitter:
        substitutePreviewed(found.particleEmitter, *component, object);
        break;
      case ComponentType::environment:
        substitutePreviewed(found.environment, *component, object);
        break;
      case ComponentType::postProcessing:
        substitutePreviewed(found.postProcessing, *component, object);
        break;
      default:
        break;
    }
  }
}

// One pass over the object's own components instead of a map lookup, shared_ptr copy and dynamic cast per
// type. A scene preview's components take the place of the object's own. Reads only the object's own components (no
// rigid body, so no parent fallback). Each map key holds exactly one final class, so static_cast is exact.
[[nodiscard]] inline RenderComponents gatherRenderComponents(const Object& object,
                                                             const ScenePreviewOverlay* preview = nullptr)
{
  RenderComponents found;

  for (const auto& [type, component] : object.getComponents())
  {
    switch (type)
    {
      case ComponentType::transform:
        found.transform = static_cast<Transform*>(component.get());
        break;
      case ComponentType::modelRenderer:
        found.modelRenderer = static_cast<ModelRenderer*>(component.get());
        break;
      case ComponentType::animator:
        found.animator = static_cast<Animator*>(component.get());
        break;
      case ComponentType::lightRenderer:
        found.lightRenderer = static_cast<LightRenderer*>(component.get());
        break;
      case ComponentType::particleEmitter:
        found.particleEmitter = static_cast<ParticleEmitter*>(component.get());
        break;
      case ComponentType::environment:
        found.environment = static_cast<Environment*>(component.get());
        break;
      case ComponentType::postProcessing:
        found.postProcessing = static_cast<PostProcessing*>(component.get());
        break;
      case ComponentType::collider:
        switch (component->getSubType())
        {
          case ComponentType::SubComponentType_boxCollider:
            found.box = static_cast<BoxCollider*>(component.get());
            break;
          case ComponentType::SubComponentType_sphereCollider:
            found.sphere = static_cast<SphereCollider*>(component.get());
            break;
          case ComponentType::SubComponentType_capsuleCollider:
            found.capsule = static_cast<CapsuleCollider*>(component.get());
            break;
          case ComponentType::SubComponentType_cylinderCollider:
            found.cylinder = static_cast<CylinderCollider*>(component.get());
            break;
          case ComponentType::SubComponentType_convexMeshCollider:
            found.convexMesh = static_cast<ConvexMeshCollider*>(component.get());
            break;
          case ComponentType::SubComponentType_staticMeshCollider:
            found.staticMesh = static_cast<StaticMeshCollider*>(component.get());
            break;
          case ComponentType::SubComponentType_terrain:
            found.terrain = static_cast<Terrain*>(component.get());
            break;
          default:
            break;
        }
        break;
      default:
        break;
    }
  }

  if (preview && !preview->empty())
  {
    applyPreview(object, *preview, found);
  }

  return found;
}

#endif //RENDERCOMPONENTS_H
