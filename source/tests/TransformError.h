#ifndef TRANSFORMERROR_H
#define TRANSFORMERROR_H

#include "objects/components/RotationConvention.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <numbers>

// How far a value read off the wire is from the one sent, and how far it may be.
namespace transformError {

// 5 world units are a meter, so this is a millimeter.
inline constexpr double maxPositionError = 0.005;
// Degrees.
inline constexpr double maxRotationError = 0.1;

inline double distanceBetween(const glm::vec3& a, const glm::vec3& b)
{
  return glm::length(glm::dvec3(a) - glm::dvec3(b));
}

inline double degreesBetween(const glm::vec3& a, const glm::vec3& b)
{
  const auto turn = glm::conjugate(eulerDegreesToQuat(a)) * eulerDegreesToQuat(b);
  const double vector = glm::length(glm::dvec3(turn.x, turn.y, turn.z));

  return 2.0 * std::atan2(vector, std::abs(static_cast<double>(turn.w))) * 180.0 / std::numbers::pi;
}

}

#endif //TRANSFORMERROR_H
