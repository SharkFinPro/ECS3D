#include <gtest/gtest.h>

#include "animation/AnimationPlayback.h"
#include "objects/components/Component.h"
#include "WireTypes.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  const uuids::uuid clipId = uuids::uuid::from_string("01234567-89ab-4def-8123-456789abcdef").value();

  struct PhaseCase {
    const char* what;
    float startPhase;
    float speed;
    bool loop;
    double tick;        // counted from the start tick
    float duration;
    float expected;
  };

  // A tick is 0.25 s and the state starts on tick 100.
  AnimationState stateOf(const float startPhase, const float speed, const bool loop)
  {
    return {.clip = clipId, .startTick = 100, .startPhase = startPhase, .speed = speed, .loop = loop};
  }

  AnimationState everyFieldSet()
  {
    return {.clip = clipId, .startTick = 12345678901ull, .startPhase = 0.25f, .speed = -2.5f, .loop = false,
            .blendSeconds = 0.4f, .sequence = 513};
  }

  net::Message packed(const AnimationState& state)
  {
    net::Message message(net::MessageType::undefined);
    packAnimationState(message, state);
    return message;
  }
}

TEST(AnimationPlayback, PhaseFollowsTheTicks)
{
  const std::vector<PhaseCase> cases = {
    {"inside the clip", 0.0f, 1.0f, true, 1.0, 1.0f, 0.25f},
    {"across the loop boundary", 0.9f, 1.0f, true, 1.0, 1.0f, 0.15f},
    {"several loops", 0.0f, 1.0f, true, 13.0, 1.0f, 0.25f},
    {"exactly a loop", 0.0f, 1.0f, true, 4.0, 1.0f, 0.0f},
    {"reversed across 0", 0.1f, -1.0f, true, 1.0, 1.0f, 0.85f},
    {"speed and duration", 0.0f, 3.0f, true, 1.0, 2.0f, 0.375f},
    {"held at the end", 0.5f, 1.0f, false, 40.0, 1.0f, 1.0f},
    {"held at the start reversed", 0.5f, -1.0f, false, 40.0, 1.0f, 0.0f},
    {"before the start tick", 0.5f, 1.0f, true, -2.0, 1.0f, 0.5f},
    {"before the start tick reversed", 0.5f, -1.0f, false, -2.0, 1.0f, 0.5f},
    {"no length looping", 0.5f, 1.0f, true, 1.0, 0.0f, 0.0f},
    {"no length", 0.5f, 1.0f, false, 0.0, 0.0f, 1.0f},
    {"no length reversed", 0.5f, -1.0f, false, 0.0, 0.0f, 0.0f},
    {"negative length", 0.5f, 1.0f, false, 0.0, -1.0f, 1.0f},
    {"speed 0", 0.5f, 0.0f, true, 7.0, 1.0f, 0.5f},
    {"speed 0 without length", 0.5f, 0.0f, false, 7.0, 0.0f, 0.5f},
    {"speed 0 looping at 1", 1.0f, 0.0f, true, 7.0, 1.0f, 0.0f},
    {"fractional tick", 0.0f, 1.0f, true, 1.5, 1.0f, 0.375f}
  };

  for (const auto& c : cases)
  {
    const AnimationState state = stateOf(c.startPhase, c.speed, c.loop);
    EXPECT_NEAR(phaseAt(state, 100.0 + c.tick, 0.25f, c.duration), c.expected, 1e-6f) << c.what;
  }
}

TEST(AnimationPlayback, PhaseKeepsPrecisionLateInAGame)
{
  AnimationState state = stateOf(0.0f, 1.0f, true);
  state.startTick = 10'000'000;

  EXPECT_NEAR(phaseAt(state, 10'000'001.5, 0.25f, 1.0f), 0.375f, 1e-6f);
}

TEST(AnimationPlayback, AStillPhaseIsKeptExactly)
{
  for (const float startPhase : {5e-7f, 0.9999995f})
  {
    EXPECT_EQ(phaseAt(stateOf(startPhase, 0.0f, false), 150.0, 0.02f, 1.0f), startPhase);
  }
}

TEST(AnimationPlayback, ALoopingPhaseThatRoundsToOneIsZero)
{
  // 50 ticks of 0.02f fall just short of a second, by less than a float below 1 can tell apart.
  EXPECT_EQ(phaseAt(stateOf(0.0f, 1.0f, true), 150.0, 0.02f, 1.0f), 0.0f);
}

TEST(AnimationPlayback, FinishesOnTheTickThatReachesTheEnd)
{
  struct Finish {
    float tickSeconds;
    float speed;
    int ticks;
  };

  // 0.02f is just short of 0.02, so 50 of them are just short of the second in either direction.
  const std::vector<Finish> cases = {
    {0.02f, 1.0f, 50},
    {0.02f, -1.0f, 50},
    {1.0f / 60.0f, 1.0f, 60},
    {1.0f / 60.0f, -1.0f, 60}
  };

  for (const auto& [tickSeconds, speed, ticks] : cases)
  {
    const AnimationState state = stateOf(speed > 0.0f ? 0.0f : 1.0f, speed, false);
    const double end = 100.0 + ticks;

    EXPECT_FALSE(finishedAt(state, end - 1.0, tickSeconds, 1.0f)) << ticks << " " << speed;
    EXPECT_TRUE(finishedAt(state, end, tickSeconds, 1.0f)) << ticks << " " << speed;
    EXPECT_TRUE(finishedAt(state, end + 1.0, tickSeconds, 1.0f)) << ticks << " " << speed;
  }
}

TEST(AnimationPlayback, NeverFinishesWhenLoopingStillOrWithoutAClip)
{
  const AnimationState once = stateOf(0.0f, 1.0f, false);
  ASSERT_TRUE(finishedAt(once, 200.0, 0.25f, 1.0f));

  AnimationState looping = once;
  looping.loop = true;
  EXPECT_FALSE(finishedAt(looping, 200.0, 0.25f, 1.0f));

  AnimationState nil = once;
  nil.clip = uuids::uuid{};
  EXPECT_FALSE(finishedAt(nil, 200.0, 0.25f, 1.0f));

  AnimationState still = stateOf(1.0f, 0.0f, false);
  EXPECT_FALSE(finishedAt(still, 200.0, 0.25f, 1.0f));
}

TEST(AnimationPlayback, StepsTheShortWayWhenLooping)
{
  struct Step {
    const char* what;
    float from;
    float to;
    bool loop;
    float expected;
  };

  const std::vector<Step> cases = {
    {"forward across the wrap", 0.9f, 0.1f, true, 0.2f},
    {"backward across the wrap", 0.1f, 0.9f, true, -0.2f},
    {"tie going up", 0.25f, 0.75f, true, 0.5f},
    {"tie going down", 0.75f, 0.25f, true, 0.5f},
    {"inside the clip", 0.2f, 0.6f, true, 0.4f},
    {"not looping", 0.9f, 0.1f, false, -0.8f}
  };

  for (const auto& c : cases)
  {
    EXPECT_NEAR(phaseStep(c.from, c.to, c.loop), c.expected, 1e-6f) << c.what;
  }
}

TEST(AnimationPlayback, AMovedPhaseWrapsOrStaysInTheClip)
{
  struct Move {
    const char* what;
    float phase;
    float by;
    bool loop;
    float expected;
  };

  const std::vector<Move> cases = {
    {"forward across the wrap", 0.9f, 0.15f, true, 0.05f},
    {"backward across the wrap", 0.1f, -0.15f, true, 0.95f},
    {"inside the clip", 0.25f, 0.125f, true, 0.375f},
    {"by nothing", 0.2f, 0.0f, true, 0.2f},
    {"a looping 1", 1.0f, 0.0f, true, 0.0f},
    {"not looping", 0.9f, -0.6f, false, 0.3f},
    {"held at the end", 0.9f, 0.5f, false, 1.0f},
    {"held at the start", 0.1f, -0.5f, false, 0.0f}
  };

  for (const auto& c : cases)
  {
    EXPECT_NEAR(movePhase(c.phase, c.by, c.loop), c.expected, 1e-6f) << c.what;
  }
}

TEST(AnimationPlayback, StateSurvivesTheWire)
{
  const AnimationState state = everyFieldSet();
  const net::Message message = packed(state);
  net::MessageReader reader(message);
  const AnimationState read = unpackAnimationState(reader);

  EXPECT_EQ(read, state);
  EXPECT_EQ(reader.remaining(), 0u);
  EXPECT_EQ(message.bytes()[0], 1);

  const net::Message again = packed(read);
  EXPECT_TRUE(std::ranges::equal(again.bytes(), message.bytes()));
}

TEST(AnimationPlayback, RefusesStatesOutOfBounds)
{
  const std::vector<std::pair<const char*, std::function<void(AnimationState&)>>> breakages = {
    {"nan phase", [](auto& state) { state.startPhase = notANumber; }},
    {"phase below 0", [](auto& state) { state.startPhase = -0.1f; }},
    {"phase above 1", [](auto& state) { state.startPhase = 1.1f; }},
    {"nan speed", [](auto& state) { state.speed = notANumber; }},
    {"infinite speed", [](auto& state) { state.speed = infinity; }},
    {"infinite blend", [](auto& state) { state.blendSeconds = infinity; }},
    {"negative blend", [](auto& state) { state.blendSeconds = -0.1f; }}
  };

  for (const auto& [what, breakage] : breakages)
  {
    AnimationState state = everyFieldSet();
    breakage(state);
    const net::Message message = packed(state);
    net::MessageReader reader(message);
    EXPECT_THROW((void)unpackAnimationState(reader), RefusedPayload) << what;
  }
}

TEST(AnimationPlayback, RefusesAnotherLayerCountAndAShortPayload)
{
  const net::Message valid = packed(everyFieldSet());

  for (const uint8_t layers : {0, 2})
  {
    std::vector<uint8_t> bytes(valid.bytes().begin(), valid.bytes().end());
    bytes[0] = layers;
    const net::Message message(net::MessageType::undefined, bytes);
    net::MessageReader reader(message);
    EXPECT_THROW((void)unpackAnimationState(reader), RefusedPayload) << static_cast<int>(layers);
  }

  const net::Message cut(net::MessageType::undefined, valid.bytes().first(valid.size() - 1));
  net::MessageReader reader(cut);
  EXPECT_THROW((void)unpackAnimationState(reader), net::MessageError);
}
