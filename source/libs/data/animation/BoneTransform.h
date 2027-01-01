#ifndef BONETRANSFORM_H
#define BONETRANSFORM_H

#include <glm/vec3.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <vector>

// Rotation, translation and uniform scale, applied in the order scale, rotate, translate.
struct BoneTransform {
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};   // w, x, y, z
  glm::vec3 translation{0.0f};
  float scale = 1.0f;

  bool operator==(const BoneTransform&) const = default;
};

using Pose = std::vector<BoneTransform>;  // one local transform per bone

// How far the squared length of a stored rotation may be from 1.
inline constexpr float rotationLengthTolerance = 1e-2f;

// False for a non-finite value too.
[[nodiscard]] inline bool isNearUnit(const glm::quat& rotation)
{
  return std::abs(glm::dot(rotation, rotation) - 1.0f) <= rotationLengthTolerance;
}

[[nodiscard]] inline BoneTransform compose(const BoneTransform& parent, const BoneTransform& local)
{
  return {
    .rotation = parent.rotation * local.rotation,
    .translation = parent.translation + parent.rotation * (parent.scale * local.translation),
    .scale = parent.scale * local.scale
  };
}

// The transform needs a non-zero scale.
[[nodiscard]] inline BoneTransform inverse(const BoneTransform& transform)
{
  const glm::quat rotation = glm::conjugate(transform.rotation);
  const float scale = 1.0f / transform.scale;
  return {
    .rotation = rotation,
    .translation = rotation * (-scale * transform.translation),
    .scale = scale
  };
}

#endif //BONETRANSFORM_H
