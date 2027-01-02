#ifndef TIMELINETRACKS_H
#define TIMELINETRACKS_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <uuid.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// How the span from a key to the next one is shaped.
enum class TimelineEase : uint8_t {
  step,
  linear,
  smooth
};

// Numbers and vectors blend between keys; bools and strings step.
using TimelineValue = std::variant<float, glm::vec2, glm::vec3, glm::vec4, bool, std::string>;

struct TimelineKey {
  float time = 0.0f;
  TimelineValue value = 0.0f;
  TimelineEase ease = TimelineEase::linear;
};

// A nil object is the timeline's owner.
struct FieldTrack {
  uuids::uuid object;
  std::string component;
  std::string field;
  std::vector<TimelineKey> keys;
};

struct CameraKey {
  float time = 0.0f;
  uuids::uuid object;
};

struct CameraTrack {
  std::vector<CameraKey> keys;
};

struct SoundKey {
  float time = 0.0f;
  uuids::uuid clip;
  float volume = 1.0f;
};

// A nil object is the timeline's owner.
struct SoundTrack {
  uuids::uuid object;
  std::vector<SoundKey> keys;
};

struct EventKey {
  float time = 0.0f;
  std::string name;
};

struct EventTrack {
  std::vector<EventKey> keys;
};

using TimelineTrack = std::variant<FieldTrack, CameraTrack, SoundTrack, EventTrack>;

struct TimelineClip {
  static constexpr std::size_t maxTracks = 256;
  static constexpr std::size_t maxKeysPerTrack = 4096;
  static constexpr float minDuration = 0.01f;
  static constexpr float maxDuration = 3600.0f;
  static constexpr std::size_t maxTextBytes = 1024;

  float duration = 5.0f; // seconds
  std::vector<TimelineTrack> tracks;
};

// Why the clip cannot be used, or nothing when it is sound.
[[nodiscard]] std::optional<std::string> timelineProblem(const TimelineClip& clip);

// The track's value at a time, held at both ends. Nothing when the track has no keys.
[[nodiscard]] std::optional<TimelineValue> sampleTrack(const FieldTrack& track, float time);

// The last key at or before the time, or nullptr.
[[nodiscard]] const CameraKey* activeCameraKey(const CameraTrack& track, double time);

// A stretch of time that playback passed: after from, or from it on, up to and including to.
struct TimelineSpan {
  double from = 0.0;
  double to = 0.0;
  bool includesFrom = false;
};

// Visits, in order, the keys inside the span. The keys are in rising time.
template <typename Key, typename Visit>
void forEachPassed(const std::vector<Key>& keys, const TimelineSpan& span, Visit&& visit)
{
  const auto timeOf = [](const Key& key) { return static_cast<double>(key.time); };
  auto key = span.includesFrom ? std::ranges::lower_bound(keys, span.from, {}, timeOf)
                               : std::ranges::upper_bound(keys, span.from, {}, timeOf);
  for (; key != keys.end() && timeOf(*key) <= span.to; ++key)
  {
    visit(*key);
  }
}

struct TimelineAdvance {
  double time = 0.0;
  bool finished = false;
  std::vector<TimelineSpan> spans; // in the order they were passed
};

// Moves playback forward. Looping keeps the time in [0, duration) and never finishes; otherwise it stops at the
// duration. A step longer than a looping clip passes it once plus the remainder. A key at the starting time is not
// passed again, so whoever starts playback visits the keys at its first time with { time, time, true }.
[[nodiscard]] TimelineAdvance advanceTimeline(double time, double seconds, double duration, bool loop);

#endif //TIMELINETRACKS_H
