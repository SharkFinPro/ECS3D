#include <gtest/gtest.h>

#include <AnimationTimeline.h>

#include <cstddef>
#include <cstdint>

namespace {
  // Told apart by their sequence.
  AnimationState stateAt(const std::uint64_t startTick, const std::uint16_t sequence)
  {
    AnimationState state;
    state.startTick = startTick;
    state.sequence = sequence;

    return state;
  }

  int shownSequence(const AnimationTimeline& timeline)
  {
    return timeline.shown() ? timeline.shown()->sequence : -1;
  }
}

TEST(AnimationTimeline, TheFirstStateShowsAtOnceEvenIfItStartsLater)
{
  AnimationTimeline timeline;
  EXPECT_EQ(timeline.shown(), nullptr);
  EXPECT_EQ(timeline.newest(), nullptr);

  timeline.receive(stateAt(100, 1));

  EXPECT_EQ(shownSequence(timeline), 1);
  ASSERT_NE(timeline.newest(), nullptr);
  EXPECT_EQ(timeline.newest()->sequence, 1);
}

TEST(AnimationTimeline, ALaterStateWaitsForItsTick)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(0, 1));
  timeline.receive(stateAt(10, 2));
  ASSERT_NE(timeline.newest(), nullptr);
  EXPECT_EQ(timeline.newest()->sequence, 2);

  timeline.advance(9.0);
  EXPECT_EQ(shownSequence(timeline), 1);

  timeline.advance(10.0);
  EXPECT_EQ(shownSequence(timeline), 2);
}

TEST(AnimationTimeline, QueuedStatesApplyInOrderAndABigAdvanceLandsOnTheLast)
{
  AnimationTimeline stepped;
  stepped.receive(stateAt(0, 1));
  stepped.receive(stateAt(10, 2));
  stepped.receive(stateAt(20, 3));

  stepped.advance(15.0);
  EXPECT_EQ(shownSequence(stepped), 2);
  stepped.advance(25.0);
  EXPECT_EQ(shownSequence(stepped), 3);

  AnimationTimeline jumped;
  jumped.receive(stateAt(0, 1));
  jumped.receive(stateAt(10, 2));
  jumped.receive(stateAt(20, 3));
  jumped.advance(1000.0);
  EXPECT_EQ(shownSequence(jumped), 3);
}

TEST(AnimationTimeline, ANewStateReplacesTheQueuedOnesThatStartWithItOrAfter)
{
  for (const std::uint64_t start : { std::uint64_t{15}, std::uint64_t{20} })
  {
    AnimationTimeline timeline;
    timeline.receive(stateAt(0, 1));
    timeline.receive(stateAt(10, 2));
    timeline.receive(stateAt(20, 3));
    timeline.receive(stateAt(30, 4));
    timeline.receive(stateAt(start, 5));

    timeline.advance(12.0);
    EXPECT_EQ(shownSequence(timeline), 2) << start;
    timeline.advance(1000.0);
    EXPECT_EQ(shownSequence(timeline), 5) << start;
  }
}

TEST(AnimationTimeline, AStateEqualToTheNewestIsIgnored)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(0, 1));
  timeline.receive(stateAt(0, 1));
  EXPECT_EQ(timeline.newest(), timeline.shown());

  timeline.receive(stateAt(10, 2));
  timeline.receive(stateAt(10, 2));
  timeline.advance(10.0);
  EXPECT_EQ(shownSequence(timeline), 2);
  EXPECT_EQ(timeline.newest(), timeline.shown());
}

TEST(AnimationTimeline, PastTheCapTheOldestQueuedIsDropped)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(0, 0));

  for (std::uint16_t i = 1; i <= AnimationTimeline::maxQueued + 1; ++i)
  {
    timeline.receive(stateAt(i * 10u, i));
  }

  // The first queued is gone, so its tick changes nothing.
  timeline.advance(10.0);
  EXPECT_EQ(shownSequence(timeline), 0);
  timeline.advance(20.0);
  EXPECT_EQ(shownSequence(timeline), 2);
}

TEST(AnimationTimeline, AStateThatStartsBeforeTheShownOneTakesOver)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(500, 1));
  timeline.receive(stateAt(5, 2));

  timeline.advance(600.0);
  EXPECT_EQ(shownSequence(timeline), 2);
}

TEST(AnimationTimeline, AStateMovedPastAPauseShowsOnceTheTicksJumpedOverIt)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(99, 1));
  timeline.advance(95.0);

  // Paused at 100 and resumed at 1000.
  timeline.receive(stateAt(999, 1));
  timeline.advance(101.0);
  EXPECT_EQ(timeline.shown()->startTick, 99u);

  timeline.advance(994.0);
  EXPECT_EQ(timeline.shown()->startTick, 999u);
}

TEST(AnimationTimeline, AMovedStateIsKeptWhenAnotherStartsOnItsTick)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(10, 1));
  timeline.advance(95.0);
  timeline.receive(stateAt(101, 2));

  timeline.receive(stateAt(1000, 2));
  timeline.receive(stateAt(1000, 3));

  timeline.advance(994.0);
  EXPECT_EQ(shownSequence(timeline), 2);
  EXPECT_EQ(timeline.shown()->startTick, 1000u);

  timeline.advance(1000.0);
  EXPECT_EQ(shownSequence(timeline), 3);
}

TEST(AnimationTimeline, ClearForgetsTheShownAndTheQueued)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(0, 1));
  timeline.receive(stateAt(10, 2));

  timeline.clear();
  EXPECT_EQ(timeline.shown(), nullptr);
  EXPECT_EQ(timeline.newest(), nullptr);

  timeline.receive(stateAt(50, 3));
  timeline.advance(1000.0);
  EXPECT_EQ(shownSequence(timeline), 3);
}
