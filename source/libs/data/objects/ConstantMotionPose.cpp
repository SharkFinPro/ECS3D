#include "ConstantMotionPose.h"
#include "components/RotationConvention.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <optional>

namespace {
  // How far along the velocity, in seconds of travel.
  double travelSeconds(const MotionSpec& motion, const double elapsed)
  {
    const double period = motion.period;
    if (!(period > 0.0))
    {
      return elapsed;
    }

    if (motion.repeat == MotionRepeat::restart)
    {
      return std::fmod(elapsed, period);
    }

    const double there = std::fmod(elapsed, 2.0 * period);
    return there <= period ? there : 2.0 * period - there;
  }

  // The turn made since the base, or nothing when it comes back round to none.
  std::optional<glm::quat> turnSince(const glm::vec3& spin, const double elapsed)
  {
    const double speed = glm::length(glm::dvec3(spin));
    // Reduced before it becomes a float, which could not hold a day of turning.
    const double angle = std::fmod(speed * elapsed, 360.0);
    if (!(speed > 0.0) || angle == 0.0)
    {
      return std::nullopt;
    }

    const auto axis = glm::vec3(glm::dvec3(spin) / speed);
    return glm::angleAxis(glm::radians(static_cast<float>(angle)), axis);
  }
}

MotionPose constantMotionPose(const MotionPose& base, const MotionSpec& motion, const double elapsedSeconds)
{
  const double elapsed = std::max(elapsedSeconds, 0.0);
  auto pose = base;

  if (motion.velocity != glm::vec3(0))
  {
    pose.position = glm::vec3(glm::dvec3(base.position) +
                              glm::dvec3(motion.velocity) * travelSeconds(motion, elapsed));
  }

  if (const auto turn = turnSince(motion.spin, elapsed))
  {
    pose.rotation = quatToEulerDegrees(eulerDegreesToQuat(base.rotation) * *turn);
  }

  return pose;
}

glm::vec3 constantMotionBaseRotation(const glm::vec3& shown, const MotionSpec& motion, const double elapsedSeconds)
{
  const auto turn = turnSince(motion.spin, std::max(elapsedSeconds, 0.0));
  return turn ? quatToEulerDegrees(eulerDegreesToQuat(shown) * glm::conjugate(*turn)) : shown;
}
