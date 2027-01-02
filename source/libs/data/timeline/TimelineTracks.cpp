#include "TimelineTracks.h"
#include "../objects/components/FiniteCheck.h"
#include <glm/common.hpp>
#include <cmath>
#include <iterator>
#include <type_traits>

namespace {
  std::optional<std::string> textProblem(const std::string& text, const char* what)
  {
    if (text.size() > TimelineClip::maxTextBytes)
    {
      return std::string(what) + " is longer than " + std::to_string(TimelineClip::maxTextBytes) + " bytes";
    }

    return std::nullopt;
  }

  std::optional<std::string> nameProblem(const std::string& name, const char* what)
  {
    if (name.empty())
    {
      return std::string(what) + " is empty";
    }

    return textProblem(name, what);
  }

  std::optional<std::string> valueProblem(const TimelineValue& value)
  {
    return std::visit([]<typename Value>(const Value& held) -> std::optional<std::string>
    {
      if constexpr (std::is_same_v<Value, std::string>)
      {
        return textProblem(held, "the value");
      }
      else if constexpr (!std::is_same_v<Value, bool>)
      {
        if (!finiteCheck::isFinite(held))
        {
          return "the value is not finite";
        }
      }

      return std::nullopt;
    }, value);
  }

  std::optional<std::string> timeProblem(const float time, const float duration)
  {
    if (!finiteCheck::isFinite(time) || time < 0.0f || time > duration)
    {
      return "the time is outside the timeline";
    }

    return std::nullopt;
  }

  // The result continues "track N".
  template <typename Key, typename Check>
  std::optional<std::string> keysProblem(const std::vector<Key>& keys, const float duration, const Check& check)
  {
    if (keys.size() > TimelineClip::maxKeysPerTrack)
    {
      return ": more than " + std::to_string(TimelineClip::maxKeysPerTrack) + " keys";
    }

    for (std::size_t i = 0; i < keys.size(); ++i)
    {
      auto problem = timeProblem(keys[i].time, duration);
      if (!problem && i > 0 && !(keys[i].time > keys[i - 1].time))
      {
        problem = "the time is not after the key before it";
      }
      if (!problem)
      {
        problem = check(keys[i]);
      }
      if (problem)
      {
        return ", key " + std::to_string(i) + ": " + *problem;
      }
    }

    return std::nullopt;
  }

  std::optional<std::string> trackProblem(const FieldTrack& track, const float duration)
  {
    auto problem = nameProblem(track.component, "the component");
    if (!problem)
    {
      problem = nameProblem(track.field, "the field");
    }
    if (problem)
    {
      return ": " + *problem;
    }

    return keysProblem(track.keys, duration, [&track](const TimelineKey& key) -> std::optional<std::string>
    {
      if (key.value.index() != track.keys.front().value.index())
      {
        return "the value is of another type than the first key's";
      }

      return valueProblem(key.value);
    });
  }

  std::optional<std::string> trackProblem(const CameraTrack& track, const float duration)
  {
    return keysProblem(track.keys, duration, [](const CameraKey& key) -> std::optional<std::string>
    {
      if (key.object.is_nil())
      {
        return "no camera object";
      }

      return std::nullopt;
    });
  }

  std::optional<std::string> trackProblem(const SoundTrack& track, const float duration)
  {
    return keysProblem(track.keys, duration, [](const SoundKey& key) -> std::optional<std::string>
    {
      if (key.clip.is_nil())
      {
        return "no sound clip";
      }

      // Written so that NaN is refused too.
      if (!(key.volume >= 0.0f && key.volume <= 1.0f))
      {
        return "the volume is outside 0 to 1";
      }

      return std::nullopt;
    });
  }

  std::optional<std::string> trackProblem(const EventTrack& track, const float duration)
  {
    return keysProblem(track.keys, duration,
                       [](const EventKey& key) { return nameProblem(key.name, "the event name"); });
  }

  float eased(const TimelineEase ease, const float amount)
  {
    switch (ease)
    {
      case TimelineEase::step:
        return 0.0f;
      case TimelineEase::smooth:
        return amount * amount * (3.0f - 2.0f * amount);
      case TimelineEase::linear:
        break;
    }

    return amount;
  }

  TimelineValue blend(const TimelineValue& from, const TimelineValue& to, const float amount)
  {
    return std::visit([&to, amount]<typename Value>(const Value& held) -> TimelineValue
    {
      if constexpr (!std::is_same_v<Value, bool> && !std::is_same_v<Value, std::string>)
      {
        if (const auto* next = std::get_if<Value>(&to))
        {
          return glm::mix(held, *next, amount);
        }
      }

      return held;
    }, from);
  }
}

std::optional<std::string> timelineProblem(const TimelineClip& clip)
{
  if (!finiteCheck::isFinite(clip.duration) || clip.duration < TimelineClip::minDuration ||
      clip.duration > TimelineClip::maxDuration)
  {
    return "the duration is outside 0.01 to 3600 seconds";
  }

  if (clip.tracks.size() > TimelineClip::maxTracks)
  {
    return "more than " + std::to_string(TimelineClip::maxTracks) + " tracks";
  }

  for (std::size_t i = 0; i < clip.tracks.size(); ++i)
  {
    const auto problem = std::visit([&clip](const auto& track) { return trackProblem(track, clip.duration); },
                                    clip.tracks[i]);
    if (problem)
    {
      return "track " + std::to_string(i) + *problem;
    }
  }

  return std::nullopt;
}

std::optional<TimelineValue> sampleTrack(const FieldTrack& track, const float time)
{
  if (track.keys.empty())
  {
    return std::nullopt;
  }

  const auto next = std::ranges::upper_bound(track.keys, time, {}, &TimelineKey::time);
  if (next == track.keys.begin())
  {
    return next->value;
  }

  const auto previous = std::prev(next);
  if (next == track.keys.end())
  {
    return previous->value;
  }

  const float amount = (time - previous->time) / (next->time - previous->time);
  return blend(previous->value, next->value, eased(previous->ease, amount));
}

const CameraKey* activeCameraKey(const CameraTrack& track, const double time)
{
  const auto next = std::ranges::upper_bound(track.keys, time, {},
                                             [](const CameraKey& key) { return static_cast<double>(key.time); });
  return next == track.keys.begin() ? nullptr : &*std::prev(next);
}

TimelineAdvance advanceTimeline(const double time, const double seconds, const double duration, const bool loop)
{
  if (!(duration > 0.0))
  {
    return { .time = 0.0, .finished = true, .spans = {} };
  }

  double from = std::isfinite(time) ? std::clamp(time, 0.0, duration) : 0.0;
  double step = std::isfinite(seconds) && seconds > 0.0 ? seconds : 0.0;

  if (!loop)
  {
    const double to = std::min(from + step, duration);
    return { .time = to, .finished = to >= duration, .spans = { { from, to, false } } };
  }

  if (step > duration)
  {
    step = duration + std::fmod(step, duration);
  }

  TimelineAdvance advance;
  double to = from + step;
  bool includesFrom = false;
  while (to >= duration)
  {
    advance.spans.push_back({ from, duration, includesFrom });
    to -= duration;
    from = 0.0;
    includesFrom = true;
  }

  advance.spans.push_back({ from, to, includesFrom });
  advance.time = to;
  return advance;
}
