#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "objects/components/Animator.h"
#include "objects/components/AudioListener.h"
#include "objects/components/AudioSource.h"
#include "objects/components/Environment.h"
#include "objects/components/PostProcessing.h"
#include "objects/components/Transform.h"
#include "objects/components/RigidBody.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/LightRenderer.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "objects/components/Script.h"
#include "objects/components/PlayerController.h"
#include "objects/components/Camera.h"
#include "objects/components/ConstantMotion.h"
#include "objects/components/FixedJoint.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/ParticleEmitter.h"
#include <memory>

void registerDataComponents(ComponentRegistry& componentRegistry)
{
  // Every component's DATA factory is registered here, in ECS3DData, because the data classes live
  // here and the data is needed everywhere (the server replicates it even when it doesn't render it).
  // Only the systems differ per app, not which component data exists.
  componentRegistry.registerComponent("Transform", [] { return std::make_shared<Transform>(); });
  componentRegistry.registerComponent("RigidBody", [] { return std::make_shared<RigidBody>(); });
  componentRegistry.registerComponent("ModelRenderer", [] { return std::make_shared<ModelRenderer>(); });
  componentRegistry.registerComponent("LightRenderer", [] { return std::make_shared<LightRenderer>(); });

  // Colliders serialize as type "Collider" + a subType; they are keyed here by that subType
  // ("Box"/"Sphere"/"Capsule"/"Cylinder"/"ConvexMesh"/"Terrain"/"StaticMesh"), which Object::loadFromJSON looks up.
  componentRegistry.registerComponent("Box", [] { return std::make_shared<BoxCollider>(); });
  componentRegistry.registerComponent("Sphere", [] { return std::make_shared<SphereCollider>(); });
  componentRegistry.registerComponent("Capsule", [] { return std::make_shared<CapsuleCollider>(); });
  componentRegistry.registerComponent("Cylinder", [] { return std::make_shared<CylinderCollider>(); });
  componentRegistry.registerComponent("ConvexMesh", [] { return std::make_shared<ConvexMeshCollider>(); });
  componentRegistry.registerComponent("Terrain", [] { return std::make_shared<Terrain>(); });
  componentRegistry.registerComponent("StaticMesh", [] { return std::make_shared<StaticMeshCollider>(); });

  // Script data is just className + a field blob; the live C# instance is attached by ECS3DScripting
  // (server only). loadFromJSON sets the className, so the factory is argless like the rest.
  componentRegistry.registerComponent("Script", [] { return std::make_shared<Script>(); });

  // Player<->object association: marks an object as owned by a player slot.
  componentRegistry.registerComponent("PlayerController", [] { return std::make_shared<PlayerController>(); });

  // A view the renderer can look through.
  componentRegistry.registerComponent("Camera", [] { return std::make_shared<Camera>(); });

  // Joins the owner's rigid body to another object's; the solver lives in ECS3DSim.
  componentRegistry.registerComponent("FixedJoint", [] { return std::make_shared<FixedJoint>(); });
  componentRegistry.registerComponent("HingeJoint", [] { return std::make_shared<HingeJoint>(); });

  // Plays a particle effect on its owner; playback lives in the renderer.
  componentRegistry.registerComponent("ParticleEmitter", [] { return std::make_shared<ParticleEmitter>(); });

  // A sound on an object, and where the scene is heard from.
  componentRegistry.registerComponent("AudioSource", [] { return std::make_shared<AudioSource>(); });
  componentRegistry.registerComponent("AudioListener", [] { return std::make_shared<AudioListener>(); });

  // Which clip its owner plays.
  componentRegistry.registerComponent("Animator", [] { return std::make_shared<Animator>(); });

  // Moves its owner by time alone; ConstantMotionRunner drives it.
  componentRegistry.registerComponent("ConstantMotion", [] { return std::make_shared<ConstantMotion>(); });

  // The sky around the scene.
  componentRegistry.registerComponent("Environment", [] { return std::make_shared<Environment>(); });

  // Post processing set over the player's own, everywhere or around a box.
  componentRegistry.registerComponent("PostProcessing", [] { return std::make_shared<PostProcessing>(); });
}
