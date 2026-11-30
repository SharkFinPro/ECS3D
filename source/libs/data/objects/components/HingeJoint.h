#ifndef HINGEJOINT_H
#define HINGEJOINT_H

#include "Component.h"
#include <glm/vec3.hpp>
#include <uuid.h>

// A hinge between the owner's rigid body and the connected object's: the two keep the anchor point together and
// may turn relative to each other only about the axis. This is data only; the solver lives in ECS3DSim.
class HingeJoint final : public Component {
public:
  HingeJoint();

  // Nil: the joint holds the owner to a fixed point in the world.
  [[nodiscard]] uuids::uuid getConnectedObject() const;
  void setConnectedObject(const uuids::uuid& connectedObject);

  // In the owner's local space, as a child object's position is: through the owner's world position, rotation and scale.
  [[nodiscard]] glm::vec3 getAnchor() const;
  void setAnchor(const glm::vec3& anchor);

  // A direction in the owner's local space (rotated, not scaled), stored normalized.
  [[nodiscard]] glm::vec3 getAxis() const;
  void setAxis(const glm::vec3& axis);

  // Whether the two jointed bodies' colliders still collide with each other.
  [[nodiscard]] bool getCollideConnected() const;
  void setCollideConnected(bool collideConnected);

  // Per second, at least zero: how fast the bearing brakes the two bodies' relative spin about the axis.
  [[nodiscard]] float getBearingDamping() const;
  void setBearingDamping(float bearingDamping);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<uuids::uuid> m_connectedObject{uuids::uuid{}};
  ComponentVariable<glm::vec3> m_anchor{glm::vec3(0)};
  ComponentVariable<glm::vec3> m_axis{glm::vec3(1, 0, 0)};
  ComponentVariable<bool> m_collideConnected{false};
  ComponentVariable<float> m_bearingDamping{0.0f};
};

#endif //HINGEJOINT_H
