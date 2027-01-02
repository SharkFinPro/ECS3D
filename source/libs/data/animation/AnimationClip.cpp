#include "AnimationClip.h"
#include "BoneTransform.h"
#include "../objects/components/FiniteCheck.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <unordered_set>

namespace {
  // Whether a channel of this many samples covers a clip of exactIntervals sample intervals.
  bool countFits(const std::size_t count, const double exactIntervals)
  {
    if (count <= 1)
    {
      return true;
    }

    // A duration meant as a whole number of samples can round just above it, and an importer may then have counted
    // either that number or one more interval. Both are taken.
    const auto intervals = static_cast<double>(count - 1);
    return intervals == std::ceil(exactIntervals - 0.01) || intervals == std::ceil(exactIntervals);
  }

  bool samplesSound(const BoneTrack& track)
  {
    return std::ranges::all_of(track.rotations, [](const glm::quat& rotation) { return isNearUnit(rotation); }) &&
           std::ranges::all_of(track.translations,
                               [](const glm::vec3& translation) { return finiteCheck::isFinite(translation); }) &&
           std::ranges::all_of(track.scales,
                               [](const float scale) { return finiteCheck::isFinite(scale) && scale >= 0.0f; });
  }

  std::optional<std::string> trackProblem(const BoneTrack& track, const double exactIntervals)
  {
    if (!samplesSound(track))
    {
      return "the track of '" + track.bone + "' has a bad sample";
    }

    if (!countFits(track.rotations.size(), exactIntervals) ||
        !countFits(track.translations.size(), exactIntervals) || !countFits(track.scales.size(), exactIntervals))
    {
      return "the track of '" + track.bone + "' has a sample count that does not fit the duration";
    }

    return std::nullopt;
  }

  std::optional<std::string> eventsProblem(const std::vector<ClipEvent>& events, const float duration)
  {
    if (events.size() > AnimationClip::maxEvents)
    {
      return "it has more than " + std::to_string(AnimationClip::maxEvents) + " events";
    }

    float previous = 0.0f;
    for (const auto& [name, time] : events)
    {
      if (name.empty() || name.size() > AnimationClip::maxEventNameBytes)
      {
        return "an event's name is empty or too long";
      }

      if (!finiteCheck::isFinite(time) || time < 0.0f || time > duration)
      {
        return "the time of the event '" + name + "' is not in the clip";
      }

      if (time < previous)
      {
        return "the events are not in the order of their times";
      }

      previous = time;
    }

    return std::nullopt;
  }
}

std::optional<std::string> clipProblem(const AnimationClip& clip)
{
  if (!finiteCheck::isFinite(clip.duration) || clip.duration < 0.0f)
  {
    return "the duration is not a time";
  }

  if (!finiteCheck::isFinite(clip.sampleRate) || !(clip.sampleRate > 0.0f))
  {
    return "the sample rate is not above 0";
  }

  const double exactIntervals = static_cast<double>(clip.duration) * clip.sampleRate;

  std::unordered_set<std::string_view> bones;
  for (const auto& track : clip.tracks)
  {
    if (track.bone.empty())
    {
      return "a track names no bone";
    }

    if (!bones.insert(track.bone).second)
    {
      return "two tracks move '" + track.bone + "'";
    }

    if (auto problem = trackProblem(track, exactIntervals))
    {
      return problem;
    }
  }

  return eventsProblem(clip.events, clip.duration);
}
