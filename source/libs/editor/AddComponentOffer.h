#ifndef ADDCOMPONENTOFFER_H
#define ADDCOMPONENTOFFER_H

#include <objects/Object.h>
#include <objects/components/Component.h>
#include <objects/components/collisions/Collider.h>
#include <array>
#include <memory>

namespace addComponentOffer {
  // The components the "Add Component" menu can attach. `checkType` is the ComponentType whose presence on the
  // object hides the entry and `key` is the ComponentRegistry name the server creates it by. Transform is
  // omitted (every object has one); scripts attach by drag and drop only.
  struct Entry
  {
    const char* label;
    const char* key;
    ComponentType checkType;
  };

  inline constexpr std::array<Entry, 19> entries {{
    { "Rigid Body",           "RigidBody",        ComponentType::rigidBody        },
    { "Hinge Joint",          "HingeJoint",       ComponentType::hingeJoint       },
    { "Constant Motion",      "ConstantMotion",   ComponentType::constantMotion   },
    { "Model Renderer",       "ModelRenderer",    ComponentType::modelRenderer    },
    { "Animator",             "Animator",         ComponentType::animator         },
    { "Light Renderer",       "LightRenderer",    ComponentType::lightRenderer    },
    { "Environment",          "Environment",      ComponentType::environment      },
    { "Post Processing",      "PostProcessing",   ComponentType::postProcessing   },
    { "Particle Emitter",     "ParticleEmitter",  ComponentType::particleEmitter  },
    { "Audio Source",         "AudioSource",      ComponentType::audioSource      },
    { "Audio Listener",       "AudioListener",    ComponentType::audioListener    },
    { "Box Collider",         "Box",              ComponentType::collider         },
    { "Sphere Collider",      "Sphere",           ComponentType::collider         },
    { "Capsule Collider",     "Capsule",          ComponentType::collider         },
    { "Cylinder Collider",    "Cylinder",         ComponentType::collider         },
    { "Convex Mesh Collider", "ConvexMesh",       ComponentType::collider         },
    { "Static Mesh Collider", "StaticMesh",       ComponentType::collider         },
    { "Player Controller",    "PlayerController", ComponentType::playerController },
    { "Camera",               "Camera",           ComponentType::camera           }
  }};

  // Whether the menu lists the entry for the object. A terrain or static mesh is static geometry, so it takes no
  // rigid body and no joint.
  [[nodiscard]] inline bool isOffered(const Object& object, const Entry& entry)
  {
    const auto& components = object.getComponents();
    if (components.contains(entry.checkType))
    {
      return false;
    }

    if (entry.checkType == ComponentType::rigidBody || entry.checkType == ComponentType::hingeJoint)
    {
      const auto collider = components.find(ComponentType::collider);

      return collider == components.end() || !static_cast<const Collider&>(*collider->second).isStaticSurface();
    }

    return true;
  }
}

#endif //ADDCOMPONENTOFFER_H
