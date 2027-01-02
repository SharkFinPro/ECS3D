#include <gtest/gtest.h>

#include "animation/AnimationPlayback.h"
#include "animation/ClipEvents.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {
  // At phases 0, 0.25, 0.75 and 1.
  AnimationClip markedClip()
  {
    return { .name = "walk", .duration = 2.0f, .tracks = {},
             .events = {{"a", 0.0f}, {"b", 0.5f}, {"c", 1.5f}, {"d", 2.0f}} };
  }

  struct Case {
    const char* what;
    ClipStretch stretch;
    std::vector<std::size_t> expected;
  };
}

TEST(ClipEvents, PassesTheEventsOfAStretchInOrder)
{
  const std::vector<Case> cases = {
    {"forward", {.from = 0.1, .to = 0.8}, {1, 2}},
    {"backward", {.from = 0.8, .to = 0.1}, {2, 1}},
    {"over the wrap", {.from = 0.9, .to = 1.3, .loop = true}, {0, 3, 1}},
    {"over the wrap backward", {.from = 0.1, .to = -0.3, .loop = true}, {0, 3, 2}},
    {"several laps", {.from = 0.1, .to = 5.1, .loop = true}, {1, 2, 0, 3}},
    {"thousands of laps back", {.from = 0.5, .to = -4000.0, .loop = true}, {1, 0, 3, 2}},
    {"from the start", {.from = 0.0, .to = 0.3, .includesFrom = true}, {0, 1}},
    {"after the start", {.from = 0.0, .to = 0.3}, {1}},
    {"starting without moving", {.from = 0.0, .to = 0.0, .includesFrom = true}, {0}},
    {"not moving", {.from = 0.25, .to = 0.25, .loop = true}, {}},
    {"a one-shot reaching its end", {.from = 0.5, .to = 1.0}, {2, 3}},
    {"a one-shot reaching its start", {.from = 0.5, .to = 0.0}, {1, 0}}
  };

  for (const auto& [what, stretch, expected] : cases)
  {
    EXPECT_EQ(crossedEvents(markedClip(), stretch), expected) << what;
  }

  auto still = markedClip();
  still.duration = 0.0f;
  EXPECT_TRUE(crossedEvents(still, {.from = 0.0, .to = 1.0, .includesFrom = true}).empty());
}

TEST(ClipEvents, StretchesThatMeetPassEveryEventOnceALap)
{
  AnimationClip clip{ .name = "walk", .duration = 1.0f, .tracks = {}, .events = {} };
  // Ticks of 0.02 s land on each of these; the playback starts on the second.
  for (const float time : {0.0f, 0.3f, 0.5f, 0.74f, 1.0f})
  {
    clip.events.push_back({ std::to_string(time), time });
  }

  constexpr int laps = 3;
  constexpr uint64_t ticksPerLap = 50;
  for (const float speed : {1.0f, -1.0f})
  {
    const AnimationState state{ .startPhase = 0.3f, .speed = speed };
    std::vector<int> counts(clip.events.size(), 0);
    double from = positionAt(state, 0.0, 0.02f, clip.duration);
    for (uint64_t tick = 1; tick <= laps * ticksPerLap; ++tick)
    {
      const double to = positionAt(state, static_cast<double>(tick), 0.02f, clip.duration);
      for (const auto index : crossedEvents(clip, { .from = from, .to = to, .loop = true }))
      {
        ++counts[index];
      }
      from = to;
    }

    EXPECT_EQ(counts, std::vector<int>(clip.events.size(), laps)) << speed;
  }
}
