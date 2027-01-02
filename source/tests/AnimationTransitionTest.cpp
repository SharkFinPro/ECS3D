#include <gtest/gtest.h>

#include <AnimationTransition.h>

#include <cmath>
#include <cstdint>

namespace {
  constexpr float tickSeconds = 0.1f;

  // Still, so that only a glide moves its phase.
  AnimationState stateAt(const std::uint64_t startTick, const float phase, const float blendSeconds,
                         const std::uint16_t sequence = 0)
  {
    return { .startTick = startTick, .startPhase = phase, .speed = 0.0f, .blendSeconds = blendSeconds,
             .sequence = sequence };
  }

  float phaseOf(const AnimationTransition& transition, const double tick, const float duration = 1.0f)
  {
    return transition.current()->phaseAtTick(tick, tickSeconds, duration);
  }

  void take(AnimationTransition& transition, const AnimationState& state, const bool resumed = false)
  {
    transition.takeOver(state, resumed, tickSeconds, 1.0f);
  }
}

TEST(AnimationTransition, AFadeIsEasedFromItsStartToItsEnd)
{
  AnimationTransition transition;
  EXPECT_EQ(transition.current(), nullptr);

  transition.start(stateAt(0, 0.0f, 1.0f));
  EXPECT_EQ(transition.weight(0.0, tickSeconds), 1.0f);

  take(transition, stateAt(10, 0.0f, 1.0f, 1));
  ASSERT_NE(transition.from(), nullptr);
  EXPECT_EQ(transition.from()->state.sequence, 0);
  EXPECT_NEAR(transition.weight(5.0, tickSeconds), 0.0f, 1e-6f);
  EXPECT_NEAR(transition.weight(10.0, tickSeconds), 0.0f, 1e-6f);
  EXPECT_NEAR(transition.weight(12.5, tickSeconds), 0.15625f, 1e-6f);
  EXPECT_NEAR(transition.weight(15.0, tickSeconds), 0.5f, 1e-6f);
  EXPECT_NEAR(transition.weight(20.0, tickSeconds), 1.0f, 1e-6f);
}

TEST(AnimationTransition, OnlyANewClipDuringAFadeKeepsThePose)
{
  AnimationTransition transition;
  transition.start(stateAt(0, 0.0f, 0.0f));
  EXPECT_FALSE(transition.keepsPose(stateAt(10, 0.0f, 1.0f, 1), false, tickSeconds));
  take(transition, stateAt(10, 0.0f, 1.0f, 1));

  EXPECT_TRUE(transition.keepsPose(stateAt(15, 0.0f, 1.0f, 2), false, tickSeconds));
  EXPECT_FALSE(transition.keepsPose(stateAt(15, 0.0f, 1.0f, 1), false, tickSeconds));
  EXPECT_FALSE(transition.keepsPose(stateAt(15, 0.0f, 0.0f, 2), false, tickSeconds));
  EXPECT_FALSE(transition.keepsPose(stateAt(20, 0.0f, 1.0f, 2), false, tickSeconds));

  take(transition, stateAt(15, 0.0f, 1.0f, 2));
  EXPECT_EQ(transition.from(), nullptr);

  take(transition, stateAt(16, 0.0f, 0.0f, 3));
  EXPECT_EQ(transition.weight(16.0, tickSeconds), 1.0f);
}

TEST(AnimationTransition, AResumeMovesTheFadeAndBothGlidesAlong)
{
  AnimationTransition transition;
  transition.start(stateAt(0, 0.0f, 0.0f));
  take(transition, stateAt(8, 0.4f, 1.0f));
  take(transition, stateAt(10, 0.0f, 1.0f, 1));
  const auto gliding = stateAt(12, 0.4f, 1.0f, 1);
  take(transition, gliding);

  auto moved = gliding;
  moved.startTick = 112;
  take(transition, moved, true);

  EXPECT_NEAR(transition.weight(115.0, tickSeconds), 0.5f, 1e-6f);
  EXPECT_NEAR(phaseOf(transition, 117.0), 0.2f, 1e-6f);
  ASSERT_NE(transition.from(), nullptr);
  EXPECT_EQ(transition.from()->state.startTick, 108u);
  EXPECT_NEAR(transition.from()->phaseAtTick(113.0, tickSeconds, 1.0f), 0.2f, 1e-6f);
}

TEST(AnimationTransition, OnlyAPhaseTheStateWasAtLeavesTheGlide)
{
  AnimationTransition transition;
  transition.start(stateAt(0, 0.0f, 0.0f));
  take(transition, stateAt(10, 0.4f, 1.0f));

  take(transition, stateAt(15, 0.4005f, 0.0f));
  EXPECT_NEAR(phaseOf(transition, 15.0), 0.2005f, 1e-6f);

  take(transition, stateAt(15, 0.41f, 0.0f));
  EXPECT_NEAR(phaseOf(transition, 15.0), 0.41f, 1e-6f);
}

TEST(AnimationTransition, ASettledGlideAndFadeDoNotComeBack)
{
  AnimationTransition transition;
  transition.start(stateAt(0, 0.0f, 0.0f));
  take(transition, stateAt(10, 0.0f, 1.0f, 1));
  take(transition, stateAt(10, 0.4f, 1.0f, 1));

  transition.settle(15.0, tickSeconds);
  EXPECT_NEAR(phaseOf(transition, 15.0), 0.2f, 1e-6f);

  transition.settle(30.0, tickSeconds);
  EXPECT_EQ(transition.weight(15.0, tickSeconds), 1.0f);
  EXPECT_NEAR(phaseOf(transition, 15.0), 0.4f, 1e-6f);

  transition.clear();
  EXPECT_EQ(transition.current(), nullptr);
}

TEST(AnimationTransition, AClipWithoutADurationGivesNumbers)
{
  AnimationTransition transition;
  transition.start({ .startTick = 0 });
  transition.takeOver({ .startTick = 10, .startPhase = 0.5f, .blendSeconds = 1.0f }, false, tickSeconds, 0.0f);

  EXPECT_TRUE(std::isfinite(phaseOf(transition, 15.0, 0.0f)));
  EXPECT_TRUE(std::isfinite(transition.weight(15.0, 0.0f)));
}
