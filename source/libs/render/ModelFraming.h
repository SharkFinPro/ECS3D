#ifndef MODELFRAMING_H
#define MODELFRAMING_H

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>

// Where a model preview draws its model and light: the bounds' center at the origin and their bounding sphere scaled to
// one size, so one set of camera limits and clip planes serves every model.
namespace modelFraming {
  constexpr float radius = 1.0f;
  // Room left around the framed sphere.
  constexpr float margin = 1.1f;

  struct Placement {
    glm::vec3 position{ 0.0f };
    float scale = 1.0f;
  };

  [[nodiscard]] inline bool isFinite(const glm::vec3& value)
  {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
  }

  // Unusable bounds (non-finite or empty) leave the model where it is, and ones with no size only center it.
  [[nodiscard]] inline Placement place(const glm::vec3& min, const glm::vec3& max)
  {
    if (!isFinite(min) || !isFinite(max) || min.x > max.x || min.y > max.y || min.z > max.z)
    {
      return {};
    }

    // In double, as the extent of a huge model overflows a float.
    const glm::dvec3 center = (glm::dvec3(min) + glm::dvec3(max)) * 0.5;
    const double halfDiagonal = glm::length(glm::dvec3(max) - glm::dvec3(min)) * 0.5;
    const float scale = halfDiagonal > 0.0 ? static_cast<float>(radius / halfDiagonal) : 1.0f;
    const float usable = std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;

    return { glm::vec3(center * -static_cast<double>(usable)), usable };
  }

  // How far a camera with this vertical field of view stands for the sphere to fit.
  [[nodiscard]] inline float framingDistance(const float fieldOfViewDegrees)
  {
    return radius * margin / std::sin(glm::radians(fieldOfViewDegrees) * 0.5f);
  }

  // The way a directional light travels to light what the camera sees from above and to the left of it.
  [[nodiscard]] inline glm::vec3 keyLightDirection(const glm::vec3& camera, const glm::vec3& target)
  {
    const glm::vec3 toTarget = target - camera;
    const float distance = glm::length(toTarget);

    if (!std::isfinite(distance) || distance <= 0.0f)
    {
      return { 0.0f, -1.0f, 0.0f };
    }

    const glm::vec3 forward = toTarget / distance;
    const glm::vec3 side = glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f));
    const float sideLength = glm::length(side);
    const glm::vec3 right = sideLength > 1e-4f ? side / sideLength : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 up = glm::cross(right, forward);

    return glm::normalize(forward + right * 0.5f - up * 0.7f);
  }
}

#endif //MODELFRAMING_H
