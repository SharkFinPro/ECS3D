#ifndef HINGEJOINT_H
#define HINGEJOINT_H

#include "Component.h"
#include <glm/vec3.hpp>
#include <uuid.h>
#include <unordered_map>

// A hinge between the owner's rigid body and the connected object's: the two keep the anchor point together and
// may turn relative to each other only about the axis. This is data only; the solver lives in ECS3DSim.
class HingeJoint final : public Component {
public:
  HingeJoint();

  // Nil: the joint holds the owner to a fixed point in the world.
  [[nodiscard]] uuids::uuid getConnectedObject() const;
  void setConnectedObject(const uuids::uuid& connectedObject);
  // Moves the authored and the live connection, unlike the setter.
  void retargetConnectedObject(const std::unordered_map<uuids::uuid, uuids::uuid>& replacements);

  // In the owner's local space, as a child object's position is: through the owner's world position, rotation and scale.
  [[nodiscard]] glm::vec3 getAnchor() const;
  void setAnchor(const glm::vec3& anchor);

  // A direction in the owner's local space (rotated, not scaled), stored normalized.
  [[nodiscard]] glm::vec3 getAxis() const;
  void setAxis(const glm::vec3& axis);
  // Whether setAxis takes `axis`; it refuses a zero or non-finite one.
  [[nodiscard]] static bool acceptsAxis(const glm::vec3& axis);

  // Whether the two jointed bodies' colliders still collide with each other.
  [[nodiscard]] bool getCollideConnected() const;
  void setCollideConnected(bool collideConnected);

  // Per second, at least zero: how fast the bearing brakes the two bodies' relative spin about the axis.
  [[nodiscard]] float getBearingDamping() const;
  void setBearingDamping(float bearingDamping);

  // Whether the turn about the axis is held between the two limits.
  [[nodiscard]] bool getLimitsEnabled() const;
  void setLimitsEnabled(bool limitsEnabled);

  // Degrees within [-180, 180], measured from the pose the joint is first solved in (0), positive turning the owner
  // right-handed about the axis relative to the other side. The pair is not reordered, so the order they are set in
  // does not matter; the solver limits to the range between the smaller and the larger. Editing a limit never moves
  // angle 0, but editing the anchor, axis or connected object rebinds the joint and so does.
  [[nodiscard]] float getLowerLimit() const;
  void setLowerLimit(float lowerLimit);

  [[nodiscard]] float getUpperLimit() const;
  void setUpperLimit(float upperLimit);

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
  ComponentVariable<bool> m_limitsEnabled{false};
  ComponentVariable<float> m_lowerLimit{-45.0f};
  ComponentVariable<float> m_upperLimit{45.0f};
};

#endif //HINGEJOINT_H
