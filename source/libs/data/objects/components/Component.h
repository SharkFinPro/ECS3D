#ifndef COMPONENT_H
#define COMPONENT_H

#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace net {
  class Message;
  class MessageReader;
}

class Object;

// Thrown by a component's unpack when it refuses a payload before changing anything (a count over its
// limit, a shape that fails validation). applyComponentEdit reports it as malformed; any other exception
// from unpack is taken to have left the component partly written.
class RefusedPayload : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

// uint8_t: this is the packed discriminator every component writes first on the wire (see
// getPackedType() below) - pinning the width keeps it at one byte instead of inheriting int's four.
enum class ComponentType : uint8_t {
  transform,
  modelRenderer,
  rigidBody,
  collider,
  lightRenderer,
  SubComponentType_none,
  SubComponentType_boxCollider,
  SubComponentType_sphereCollider,
  script,
  playerController,
  camera,
  SubComponentType_capsuleCollider,
  SubComponentType_convexMeshCollider,
  SubComponentType_terrain,
  hingeJoint,
  SubComponentType_cylinderCollider,
  fixedJoint,
  particleEmitter,
  audioListener,
  audioSource,
  environment,
  postProcessing,
  constantMotion,
  SubComponentType_staticMeshCollider,
  animator,
  // Sentinel: total enumerator count, for compile-time completeness checks (see scripting's
  // BindingCoverage.h). Never a real component - new types are appended just above it (the packed
  // value is the wire discriminator, so order among real types still matters).
  count
};

const std::unordered_map<ComponentType, std::string> componentTypeToString {
  {ComponentType::transform, "Transform"},
  {ComponentType::modelRenderer, "Model Renderer"},
  {ComponentType::rigidBody, "Rigid Body"},
  {ComponentType::SubComponentType_boxCollider, "Box Collider"},
  {ComponentType::SubComponentType_sphereCollider, "Sphere Collider"},
  {ComponentType::SubComponentType_capsuleCollider, "Capsule Collider"},
  {ComponentType::SubComponentType_convexMeshCollider, "Convex Mesh Collider"},
  {ComponentType::SubComponentType_terrain, "Terrain"},
  {ComponentType::lightRenderer, "Light Renderer"},
  {ComponentType::script, "Script"},
  {ComponentType::playerController, "Player Controller"},
  {ComponentType::camera, "Camera"},
  {ComponentType::hingeJoint, "Hinge Joint"},
  {ComponentType::SubComponentType_cylinderCollider, "Cylinder Collider"},
  {ComponentType::fixedJoint, "Fixed Joint"},
  {ComponentType::particleEmitter, "Particle Emitter"},
  {ComponentType::audioListener, "Audio Listener"},
  {ComponentType::audioSource, "Audio Source"},
  {ComponentType::environment, "Environment"},
  {ComponentType::postProcessing, "Post Processing"},
  {ComponentType::constantMotion, "Constant Motion"},
  {ComponentType::SubComponentType_staticMeshCollider, "Static Mesh Collider"},
  {ComponentType::animator, "Animator"}
};

const std::unordered_map<ComponentType, ComponentType> subComponentTypeToParent {
  {ComponentType::SubComponentType_boxCollider, ComponentType::collider},
  {ComponentType::SubComponentType_sphereCollider, ComponentType::collider},
  {ComponentType::SubComponentType_capsuleCollider, ComponentType::collider},
  {ComponentType::SubComponentType_convexMeshCollider, ComponentType::collider},
  {ComponentType::SubComponentType_terrain, ComponentType::collider},
  {ComponentType::SubComponentType_cylinderCollider, ComponentType::collider},
  {ComponentType::SubComponentType_staticMeshCollider, ComponentType::collider}
};

// Maps a packed ComponentType (the discriminator each component writes first in pack()) back to its
// ComponentRegistry factory key, so unpack() can reconstruct components from scratch. Colliders pack
// their subtype, which is keyed by "Box"/"Sphere"/"Capsule"/"Cylinder"/"ConvexMesh"/"Terrain"/"StaticMesh"
// (matching Object::loadFromJSON's registry lookup).
const std::unordered_map<ComponentType, std::string> componentTypeToRegistryKey {
  {ComponentType::transform, "Transform"},
  {ComponentType::modelRenderer, "ModelRenderer"},
  {ComponentType::rigidBody, "RigidBody"},
  {ComponentType::lightRenderer, "LightRenderer"},
  {ComponentType::SubComponentType_boxCollider, "Box"},
  {ComponentType::SubComponentType_sphereCollider, "Sphere"},
  {ComponentType::SubComponentType_capsuleCollider, "Capsule"},
  {ComponentType::SubComponentType_convexMeshCollider, "ConvexMesh"},
  {ComponentType::SubComponentType_terrain, "Terrain"},
  {ComponentType::script, "Script"},
  {ComponentType::playerController, "PlayerController"},
  {ComponentType::camera, "Camera"},
  {ComponentType::hingeJoint, "HingeJoint"},
  {ComponentType::SubComponentType_cylinderCollider, "Cylinder"},
  {ComponentType::fixedJoint, "FixedJoint"},
  {ComponentType::particleEmitter, "ParticleEmitter"},
  {ComponentType::audioListener, "AudioListener"},
  {ComponentType::audioSource, "AudioSource"},
  {ComponentType::environment, "Environment"},
  {ComponentType::postProcessing, "PostProcessing"},
  {ComponentType::constantMotion, "ConstantMotion"},
  {ComponentType::SubComponentType_staticMeshCollider, "StaticMesh"},
  {ComponentType::animator, "Animator"}
};

class ComponentVariableBase {
public:
  virtual ~ComponentVariableBase() = default;

  virtual void start()
  {
    m_live = true;
  }

  void stop()
  {
    m_live = false;
  }

  [[nodiscard]] bool isLive() const
  {
    return m_live;
  }

protected:
  bool m_live = false;
};

template <typename T>
class ComponentVariable final : public ComponentVariableBase {
public:
  explicit ComponentVariable(const T& initialValue)
    : m_initialValue(initialValue), m_liveValue(initialValue)
  {}

  void start() override
  {
    ComponentVariableBase::start();

    m_liveValue = m_initialValue;
  }

  // Deliberately by value, and the only reader: a reference would name whichever member is active at
  // the time, and start() swaps which one that is.
  [[nodiscard]] T get() const
  {
    return m_live ? m_liveValue : m_initialValue;
  }

  [[nodiscard]] T getInitialValue() const
  {
    return m_initialValue;
  }

  void set(const T& newValue)
  {
    if (m_live)
    {
      m_liveValue = newValue;
    }
    else
    {
      m_initialValue = newValue;
    }
  }

  // Swaps the authored and the live value for what replacements maps each to, where it has an entry.
  template <typename Map>
  void replace(const Map& replacements)
  {
    for (T* value : { &m_initialValue, &m_liveValue })
    {
      if (const auto it = replacements.find(*value); it != replacements.end())
      {
        *value = it->second;
      }
    }
  }

private:
  T m_initialValue;
  T m_liveValue;
};

// Data-only base. start()/stop() manage the play-vs-stopped ComponentVariable state the server needs.
class Component {
public:
  explicit Component(ComponentType type, ComponentType subType = ComponentType::SubComponentType_none);
  virtual ~Component() = default;

  // m_variables holds raw pointers into this object, so a copy would register the original's variables
  // and leave its own permanently stopped. Components are shared through shared_ptr, never copied.
  Component(const Component&) = delete;
  Component& operator=(const Component&) = delete;

  [[nodiscard]] ComponentType getType() const;

  [[nodiscard]] ComponentType getSubType() const;

  // The discriminator this component writes first in pack(): its subtype where it has one (a collider
  // packs its shape), otherwise its type. An unpack has to match this before it reads any fields, since
  // two shapes stored under the same map key have different field layouts.
  [[nodiscard]] ComponentType getPackedType() const;

  void setOwner(Object* owner);
  [[nodiscard]] Object* getOwner() const;

  [[nodiscard]] bool markedAsDeleted() const;

  void markAsDeleted();

  virtual void start();

  virtual void stop();

  // Whether start() has run with no stop() since, so that writes land in the live values.
  [[nodiscard]] bool isStarted() const;

  [[nodiscard]] virtual nlohmann::json serialize() = 0;

  virtual void loadFromJSON(const nlohmann::json& componentData) = 0;

  virtual void pack(net::Message& message) const = 0;

  virtual void unpack(net::MessageReader& messageReader) = 0;

protected:
  ComponentType m_type;
  ComponentType m_subType;

  Object* m_owner = nullptr;

  bool m_shouldDelete = false;

  bool m_isStarted = false;

  std::vector<ComponentVariableBase*> m_variables;

  void loadVariable(ComponentVariableBase& variable);
};



#endif //COMPONENT_H
