#include "BoneSampling.h"

BoneTransform boneAt(const Skeleton& skeleton, const BoundClip* clip, const AnimationState& state, const double tick,
                     const float tickSeconds, const std::size_t bone)
{
  if (!clip)
  {
    return sampleModelBone(skeleton, nullptr, nullptr, 0.0f, false, bone);
  }

  const auto& animation = clip->clip->clip;
  const float seconds = phaseAt(state, tick, tickSeconds, animation.duration) * animation.duration;

  return sampleModelBone(skeleton, &animation, &clip->binding, seconds, state.loop, bone);
}
