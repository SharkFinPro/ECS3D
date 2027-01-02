#include "SkeletonMatch.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <string_view>

namespace {
  constexpr float relativeTolerance = 1e-4f;
  constexpr float absoluteTolerance = 1e-5f;
  constexpr float rotationTolerance = 1e-6f;

  float largestOffset(const Skeleton& skeleton)
  {
    float largest = 0.0f;
    for (const auto& bone : skeleton.getBones())
    {
      largest = std::max(largest, glm::length(bone.rest.translation));
    }

    return largest;
  }

  std::string_view parentName(const Skeleton& skeleton, const Bone& bone)
  {
    return bone.parent < 0 ? std::string_view() : std::string_view(skeleton.getBones()[bone.parent].name);
  }

  bool restMatches(const BoneTransform& a, const BoneTransform& b, const float translationTolerance)
  {
    // q and -q are the same rotation.
    return std::abs(glm::dot(a.rotation, b.rotation)) >= 1.0f - rotationTolerance &&
           glm::distance(a.translation, b.translation) <= translationTolerance &&
           std::abs(a.scale - b.scale) <= relativeTolerance * std::max(a.scale, b.scale);
  }
}

bool bonesMatch(const Skeleton& a, const Skeleton& b)
{
  if (a.getBones().size() != b.getBones().size())
  {
    return false;
  }

  const float size = std::max(largestOffset(a), largestOffset(b));
  const float translationTolerance = std::max(absoluteTolerance, relativeTolerance * size);

  // Names are unique, so equal counts and every bone of one found in the other pair them all.
  return std::ranges::all_of(a.getBones(), [&](const Bone& bone) {
    const int found = b.findBone(bone.name);
    if (found < 0)
    {
      return false;
    }

    const auto& other = b.getBones()[found];

    return parentName(a, bone) == parentName(b, other) && restMatches(bone.rest, other.rest, translationTolerance);
  });
}

std::vector<std::string> bonesMissing(const AnimationClip& clip, const Skeleton& skeleton)
{
  std::vector<std::string> missing;
  for (const auto& track : clip.tracks)
  {
    if (skeleton.findBone(track.bone) < 0)
    {
      missing.push_back(track.bone);
    }
  }

  return missing;
}
