#ifndef ORBITCAMERA_H
#define ORBITCAMERA_H

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>

// A preview view's camera: circles a target, so what is there can be looked at from any side.
class OrbitCamera
{
public:
  static constexpr float minPitchDegrees = -89.0f;
  static constexpr float maxPitchDegrees = 89.0f;
  static constexpr float minDistance = 0.5f;
  static constexpr float maxDistance = 500.0f;
  static constexpr float degreesPerPixel = 0.3f;
  // Distance multiplier per wheel step toward the target.
  static constexpr float zoomPerStep = 0.9f;
  static constexpr float defaultYawDegrees = 45.0f;
  static constexpr float defaultPitchDegrees = 25.0f;

  // Dragging right swings the camera left around the target, so the scene turns with the pointer; dragging down
  // raises the camera.
  void orbit(const float deltaXPixels, const float deltaYPixels)
  {
    if (!std::isfinite(deltaXPixels) || !std::isfinite(deltaYPixels))
    {
      return;
    }

    m_yawDegrees = wrapDegrees(m_yawDegrees - deltaXPixels * degreesPerPixel);
    m_pitchDegrees = std::clamp(m_pitchDegrees + deltaYPixels * degreesPerPixel, minPitchDegrees, maxPitchDegrees);
  }

  void zoom(const float wheelSteps)
  {
    if (!std::isfinite(wheelSteps))
    {
      return;
    }

    m_distance = std::clamp(m_distance * std::pow(zoomPerStep, wheelSteps), m_minDistance, m_maxDistance);
  }

  void setDistance(const float distance)
  {
    if (std::isfinite(distance))
    {
      m_distance = std::clamp(distance, m_minDistance, m_maxDistance);
    }
  }

  // Replaces minDistance and maxDistance for this camera; limits that are not positive and in order change nothing.
  void setDistanceLimits(const float nearest, const float farthest)
  {
    if (!std::isfinite(nearest) || !std::isfinite(farthest) || nearest <= 0.0f || nearest > farthest)
    {
      return;
    }

    m_minDistance = nearest;
    m_maxDistance = farthest;
    m_distance = std::clamp(m_distance, m_minDistance, m_maxDistance);
  }

  void resetAngles()
  {
    m_yawDegrees = defaultYawDegrees;
    m_pitchDegrees = defaultPitchDegrees;
  }

  [[nodiscard]] glm::vec3 position() const
  {
    const float yaw = glm::radians(m_yawDegrees);
    const float pitch = glm::radians(m_pitchDegrees);
    const glm::vec3 offset(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));

    return m_target + offset * m_distance;
  }

  // Up is +Y, as for a scene camera; the pitch limits keep the view direction off that axis.
  [[nodiscard]] glm::mat4 viewMatrix() const
  {
    return glm::lookAtRH(position(), m_target, glm::vec3(0.0f, 1.0f, 0.0f));
  }

  [[nodiscard]] float yawDegrees() const
  {
    return m_yawDegrees;
  }

  [[nodiscard]] float pitchDegrees() const
  {
    return m_pitchDegrees;
  }

  [[nodiscard]] float distance() const
  {
    return m_distance;
  }

  [[nodiscard]] const glm::vec3& target() const
  {
    return m_target;
  }

  void setTarget(const glm::vec3& target)
  {
    m_target = target;
  }

private:
  [[nodiscard]] static float wrapDegrees(const float degrees)
  {
    float wrapped = std::fmod(degrees, 360.0f);

    if (wrapped < 0.0f)
    {
      wrapped += 360.0f;
    }

    return wrapped >= 360.0f ? 0.0f : wrapped;
  }

  glm::vec3 m_target{0.0f};
  float m_yawDegrees = defaultYawDegrees;
  float m_pitchDegrees = defaultPitchDegrees;
  float m_distance = 8.0f;
  float m_minDistance = minDistance;
  float m_maxDistance = maxDistance;
};

#endif //ORBITCAMERA_H
