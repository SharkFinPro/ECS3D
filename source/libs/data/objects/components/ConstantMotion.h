#ifndef CONSTANTMOTION_H
#define CONSTANTMOTION_H

#include "Component.h"
#include "../ConstantMotionPose.h"
#include <glm/vec3.hpp>

// Moves its owner by time alone: a constant spin and a velocity that can repeat. The server writes the pose while
// the scene runs (ConstantMotionRunner).
class ConstantMotion final : public Component {
public:
  ConstantMotion();

  // Degrees per second about the owner's own axes: the direction is the spin axis and the length the speed.
  [[nodiscard]] glm::vec3 getSpin() const;
  void setSpin(const glm::vec3& spin);

  // Units per second in the parent's space.
  [[nodiscard]] glm::vec3 getVelocity() const;
  void setVelocity(const glm::vec3& velocity);

  // Seconds after which the velocity's travel repeats; 0 never does. A negative value becomes 0.
  [[nodiscard]] float getPeriod() const;
  void setPeriod(float period);

  [[nodiscard]] MotionRepeat getRepeat() const;
  void setRepeat(MotionRepeat repeat);

  [[nodiscard]] MotionSpec getMotion() const;

  // False when both the spin and the velocity are zero.
  [[nodiscard]] bool isMoving() const;

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<glm::vec3> m_spin{glm::vec3(0)};
  ComponentVariable<glm::vec3> m_velocity{glm::vec3(0)};
  ComponentVariable<float> m_period{0.0f};
  ComponentVariable<MotionRepeat> m_repeat{MotionRepeat::restart};
};

#endif //CONSTANTMOTION_H
