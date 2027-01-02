#include "PoseMath.h"
#include "AnimationClip.h"
#include "Skeleton.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {
  // The shorter way round, back at unit length.
  glm::quat nlerp(const glm::quat& a, const glm::quat& b, const float fraction)
  {
    const glm::quat closer = glm::dot(a, b) < 0.0f ? -b : b;
    return glm::normalize(a * (1.0f - fraction) + closer * fraction);
  }

  BoneTransform mix(const BoneTransform& a, const BoneTransform& b, const float fraction)
  {
    return {
      .rotation = nlerp(a.rotation, b.rotation, fraction),
      .translation = glm::mix(a.translation, b.translation, fraction),
      .scale = glm::mix(a.scale, b.scale, fraction)
    };
  }

  double clipSeconds(const AnimationClip& clip, const float seconds, const bool loop)
  {
    const double duration = clip.duration;
    if (!(duration > 0.0) || !std::isfinite(seconds))
    {
      return 0.0;
    }

    if (!loop)
    {
      return std::clamp(static_cast<double>(seconds), 0.0, duration);
    }

    double wrapped = std::fmod(static_cast<double>(seconds), duration);
    if (wrapped < 0.0)
    {
      wrapped += duration;
    }

    // Adding the duration to a tiny negative rest can round up to the duration itself.
    return wrapped < duration ? wrapped : 0.0;
  }

  // The two samples a time falls between, and how far it is from the first to the second.
  struct Between {
    std::size_t first = 0;
    std::size_t second = 0;
    float fraction = 0.0f;
  };

  Between samplesAround(const AnimationClip& clip, const std::size_t count, const double seconds)
  {
    if (count < 2)
    {
      return {};
    }

    const double rate = clip.sampleRate;
    const double position = seconds * rate;
    const std::size_t lastFirst = count - 2;
    std::size_t first = 0;
    if (position > 0.0)
    {
      first = position < static_cast<double>(lastFirst) ? static_cast<std::size_t>(position) : lastFirst;
    }

    const double start = static_cast<double>(first) / rate;
    const double end = first == lastFirst ? clip.duration : static_cast<double>(first + 1) / rate;
    const double fraction = end > start ? std::clamp((seconds - start) / (end - start), 0.0, 1.0) : 1.0;

    return {first, first + 1, static_cast<float>(fraction)};
  }

  void sampleTrack(const AnimationClip& clip, const BoneTrack& track, const double seconds, BoneTransform& out)
  {
    if (!track.rotations.empty())
    {
      const auto at = samplesAround(clip, track.rotations.size(), seconds);
      out.rotation = nlerp(track.rotations[at.first], track.rotations[at.second], at.fraction);
    }

    if (!track.translations.empty())
    {
      const auto at = samplesAround(clip, track.translations.size(), seconds);
      out.translation = glm::mix(track.translations[at.first], track.translations[at.second], at.fraction);
    }

    if (!track.scales.empty())
    {
      const auto at = samplesAround(clip, track.scales.size(), seconds);
      out.scale = glm::mix(track.scales[at.first], track.scales[at.second], at.fraction);
    }
  }

  // The bone on its parent, at a time already within the clip.
  BoneTransform sampleBone(const AnimationClip& clip, const ClipBinding& binding, const double seconds,
                           const std::size_t bone)
  {
    BoneTransform local = binding.rest[bone];

    const int32_t track = binding.trackOfBone[bone];
    if (track >= 0)
    {
      sampleTrack(clip, clip.tracks[static_cast<std::size_t>(track)], seconds, local);
    }

    return local;
  }
}

ClipBinding bindClip(const AnimationClip& clip, const Skeleton& skeleton)
{
  ClipBinding binding;
  binding.rest.reserve(skeleton.getBones().size());
  binding.trackOfBone.reserve(skeleton.getBones().size());

  for (const auto& bone : skeleton.getBones())
  {
    const auto track = std::ranges::find(clip.tracks, bone.name, &BoneTrack::bone);
    binding.rest.push_back(bone.rest);
    binding.trackOfBone.push_back(track == clip.tracks.end() ? -1
                                    : static_cast<int32_t>(track - clip.tracks.begin()));
  }

  return binding;
}

void samplePose(const AnimationClip& clip, const ClipBinding& binding, const float seconds, const bool loop, Pose& out)
{
  const double time = clipSeconds(clip, seconds, loop);
  out.resize(binding.rest.size());

  for (std::size_t bone = 0; bone < out.size(); ++bone)
  {
    out[bone] = sampleBone(clip, binding, time, bone);
  }
}

BoneTransform sampleModelBone(const Skeleton& skeleton, const AnimationClip* clip, const ClipBinding* binding,
                              const float seconds, const bool loop, const std::size_t bone)
{
  const auto& bones = skeleton.getBones();
  if (bone >= bones.size())
  {
    return {};
  }

  const bool playing = clip && binding;
  const double time = playing ? clipSeconds(*clip, seconds, loop) : 0.0;

  const auto local = [&](const std::size_t index) {
    return playing ? sampleBone(*clip, *binding, time, index) : bones[index].rest;
  };

  BoneTransform model = local(bone);
  for (int16_t parent = bones[bone].parent; parent >= 0; parent = bones[static_cast<std::size_t>(parent)].parent)
  {
    model = compose(local(static_cast<std::size_t>(parent)), model);
  }

  return model;
}

void blendPoses(const Pose& a, const Pose& b, const float weight, Pose& out)
{
  // Not std::clamp, which would pass a NaN weight on to every bone.
  const float clamped = weight > 0.0f ? std::min(weight, 1.0f) : 0.0f;
  const std::size_t count = std::min(a.size(), b.size());
  out.resize(count);

  for (std::size_t bone = 0; bone < count; ++bone)
  {
    out[bone] = mix(a[bone], b[bone], clamped);
  }
}

void resolveModelPose(const Skeleton& skeleton, const Pose& local, std::vector<BoneTransform>& model)
{
  const auto& bones = skeleton.getBones();
  const std::size_t count = std::min(bones.size(), local.size());
  model.resize(count);

  for (std::size_t bone = 0; bone < count; ++bone)
  {
    const int16_t parent = bones[bone].parent;
    model[bone] = parent < 0 ? local[bone] : compose(model[static_cast<std::size_t>(parent)], local[bone]);
  }
}
