#ifndef CONSTANTMOTIONPOSE_H
#define CONSTANTMOTIONPOSE_H

#include <glm/vec3.hpp>
#include <cstdint>

enum class MotionRepeat : uint8_t {
  restart,
  backAndForth
};

// The authored values of a ConstantMotion.
struct MotionSpec {
  glm::vec3 spin{0};
  glm::vec3 velocity{0};
  float period = 0.0f;
  MotionRepeat repeat = MotionRepeat::restart;

  bool operator==(const MotionSpec&) const = default;
};

// A local position and rotation (degrees).
struct MotionPose {
  glm::vec3 position{0};
  glm::vec3 rotation{0};
};

// The pose elapsedSeconds after the motion left base, in closed form so the server and views agree however long it
// has run. A negative time reads as 0.
[[nodiscard]] MotionPose constantMotionPose(const MotionPose& base, const MotionSpec& motion, double elapsedSeconds);

// The base rotation from which the motion shows the given one at elapsedSeconds.
[[nodiscard]] glm::vec3 constantMotionBaseRotation(const glm::vec3& shown, const MotionSpec& motion,
                                                   double elapsedSeconds);

#endif //CONSTANTMOTIONPOSE_H
