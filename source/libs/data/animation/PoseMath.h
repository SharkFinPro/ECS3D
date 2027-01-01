#ifndef POSEMATH_H
#define POSEMATH_H

#include "BoneTransform.h"
#include <cstdint>
#include <vector>

struct AnimationClip;
class Skeleton;

// A clip's tracks matched to a skeleton's bones by name, made once per pair and reused for every sample.
struct ClipBinding {
  Pose rest;                          // what a bone without a track keeps
  std::vector<int32_t> trackOfBone;   // per bone, an index into the clip's tracks, or -1
};

[[nodiscard]] ClipBinding bindClip(const AnimationClip& clip, const Skeleton& skeleton);

// The binding must come from this clip.
void samplePose(const AnimationClip& clip, const ClipBinding& binding, float seconds, bool loop, Pose& out);

// A weight of 0 gives a and 1 gives b. out may be a or b.
void blendPoses(const Pose& a, const Pose& b, float weight, Pose& out);

// Places every bone relative to the model instead of its parent.
void resolveModelPose(const Skeleton& skeleton, const Pose& local, std::vector<BoneTransform>& model);

#endif //POSEMATH_H
