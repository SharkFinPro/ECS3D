#ifndef ROTATIONCONVENTION_H
#define ROTATIONCONVENTION_H

#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>

// The one Euler (degrees) <-> orientation mapping every system shares. glm's Euler constructor composes
// Rz * Ry * Rx, the order the renderer, colliders and physics all apply.
[[nodiscard]] inline glm::quat eulerDegreesToQuat(const glm::vec3& degrees)
{
  return glm::quat(glm::radians(degrees));
}

[[nodiscard]] inline glm::vec3 quatToEulerDegrees(const glm::quat& orientation)
{
  // Near yaw +/-90, glm::eulerAngles takes x and z each from rounding noise; they can disagree, which gives back
  // another orientation. There z is solved from the x already chosen, so any x gives the same orientation.
  constexpr float nearLock = 0.01f;

  const auto m = glm::mat3_cast(orientation);
  const float cosY = std::hypot(m[1][2], m[2][2]);
  if (cosY > nearLock)
  {
    return glm::degrees(glm::eulerAngles(orientation));
  }

  const float x = std::atan2(m[1][2], m[2][2]);
  const float s = std::sin(x);
  const float c = std::cos(x);
  const float z = std::atan2(s * m[2][0] - c * m[1][0], c * m[1][1] - s * m[2][1]);

  return glm::degrees(glm::vec3(x, std::atan2(-m[0][2], cosY), z));
}

#endif //ROTATIONCONVENTION_H
