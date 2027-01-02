#include "ClipEvents.h"
#include "AnimationPlayback.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace {
  // Where an event at this phase is first passed, as a distance in the direction of play, or nothing.
  std::optional<double> passedAt(const double phase, const ClipStretch& stretch)
  {
    const double direction = stretch.to < stretch.from ? -1.0 : 1.0;
    if (stretch.includesFrom && std::abs(phase - stretch.from) <= phaseEndTolerance)
    {
      return direction * phase;
    }

    const double start = direction * stretch.from + phaseEndTolerance;
    double at = direction * phase;
    if (stretch.loop)
    {
      // Computed rather than stepped to, since a stretch can be thousands of laps.
      const double laps = std::floor(start - at);
      at += at + laps > start ? laps : laps + 1.0;
    }

    if (at > start && at <= direction * stretch.to + phaseEndTolerance)
    {
      return at;
    }

    return std::nullopt;
  }
}

std::vector<std::size_t> crossedEvents(const AnimationClip& clip, const ClipStretch& stretch)
{
  if (clip.events.empty() || !(clip.duration > 0.0f))
  {
    return {};
  }

  std::vector<std::pair<double, std::size_t>> passed;
  for (std::size_t i = 0; i < clip.events.size(); ++i)
  {
    if (const auto at = passedAt(static_cast<double>(clip.events[i].time) / clip.duration, stretch))
    {
      passed.emplace_back(*at, i);
    }
  }

  // By distance, then by index.
  std::ranges::sort(passed);

  std::vector<std::size_t> indices;
  indices.reserve(passed.size());
  for (const auto& [at, index] : passed)
  {
    indices.push_back(index);
  }

  return indices;
}

std::vector<ClipEvent> eventsWithin(std::vector<ClipEvent> events, const float duration)
{
  for (auto& event : events)
  {
    event.time = std::min(event.time, duration);
  }

  return events;
}
