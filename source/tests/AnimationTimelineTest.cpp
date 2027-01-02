#include <gtest/gtest.h>

#include <AnimationTimeline.h>

#include <cstddef>
#include <cstdint>
#include <vector>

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

  void advance(AnimationTimeline& timeline, const double tick)
  {
    timeline.advance(tick, [](const AnimationState&, bool) {});
  }

  // The resumed flag of every state that takes over by the tick.
  std::vector<bool> resumedBy(AnimationTimeline& timeline, const double tick)
  {
    std::vector<bool> resumed;
    timeline.advance(tick, [&resumed](const AnimationState&, const bool flag) { resumed.push_back(flag); });

    return resumed;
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

  advance(timeline, 9.0);
  EXPECT_EQ(shownSequence(timeline), 1);

  advance(timeline, 10.0);
  EXPECT_EQ(shownSequence(timeline), 2);
}

TEST(AnimationTimeline, QueuedStatesApplyInOrderAndABigAdvanceLandsOnTheLast)
{
  AnimationTimeline stepped;
  stepped.receive(stateAt(0, 1));
  stepped.receive(stateAt(10, 2));
  stepped.receive(stateAt(20, 3));

  advance(stepped, 15.0);
  EXPECT_EQ(shownSequence(stepped), 2);
  advance(stepped, 25.0);
  EXPECT_EQ(shownSequence(stepped), 3);

  AnimationTimeline jumped;
  jumped.receive(stateAt(0, 1));
  jumped.receive(stateAt(10, 2));
  jumped.receive(stateAt(20, 3));
  advance(jumped, 1000.0);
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

    advance(timeline, 12.0);
    EXPECT_EQ(shownSequence(timeline), 2) << start;
    advance(timeline, 1000.0);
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
  advance(timeline, 10.0);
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
  advance(timeline, 10.0);
  EXPECT_EQ(shownSequence(timeline), 0);
  advance(timeline, 20.0);
  EXPECT_EQ(shownSequence(timeline), 2);
}

TEST(AnimationTimeline, AStateThatStartsBeforeTheShownOneTakesOver)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(500, 1));
  timeline.receive(stateAt(5, 2));

  advance(timeline, 600.0);
  EXPECT_EQ(shownSequence(timeline), 2);
}

TEST(AnimationTimeline, AStateMovedPastAPauseShowsOnceTheTicksJumpedOverIt)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(99, 1));
  advance(timeline, 95.0);

  // Paused at 100 and resumed at 1000.
  timeline.notePause();
  timeline.receive(stateAt(999, 1));
  advance(timeline, 101.0);
  EXPECT_EQ(timeline.shown()->startTick, 99u);

  advance(timeline, 994.0);
  EXPECT_EQ(timeline.shown()->startTick, 999u);
}

TEST(AnimationTimeline, AMovedStateIsKeptWhenAnotherStartsOnItsTick)
{
  AnimationTimeline timeline;
  timeline.receive(stateAt(10, 1));
  advance(timeline, 95.0);
  timeline.receive(stateAt(101, 2));

  timeline.notePause();
  timeline.receive(stateAt(1000, 2));
  timeline.receive(stateAt(1000, 3));

  advance(timeline, 994.0);
  EXPECT_EQ(shownSequence(timeline), 2);
  EXPECT_EQ(timeline.shown()->startTick, 1000u);

  advance(timeline, 1000.0);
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
  advance(timeline, 1000.0);
  EXPECT_EQ(shownSequence(timeline), 3);
}

TEST(AnimationTimeline, OnlyAStateMovedPastAJumpOfTheTicksIsResumed)
{
  AnimationTimeline paused;
  paused.receive(stateAt(99, 1));
  advance(paused, 95.0);
  paused.notePause();
  paused.receive(stateAt(999, 1));
  EXPECT_EQ(resumedBy(paused, 994.0), std::vector<bool>{ true });

  // The same state again, as a script sends it: the ticks just go on.
  AnimationTimeline repeated;
  repeated.receive(stateAt(10, 1));
  advance(repeated, 14.0);
  repeated.receive(stateAt(16, 1));
  EXPECT_EQ(resumedBy(repeated, 15.0), std::vector<bool>{});
  EXPECT_EQ(resumedBy(repeated, 16.0), std::vector<bool>{ false });
  // Not even when a frame's tick has jumped, and it waits for its own tick.
  repeated.receive(stateAt(18, 1));
  EXPECT_EQ(resumedBy(repeated, 17.5), std::vector<bool>{});
  EXPECT_EQ(resumedBy(repeated, 30.0), std::vector<bool>{ false });

  AnimationTimeline other;
  other.receive(stateAt(10, 1));
  advance(other, 11.0);
  other.receive(stateAt(500, 2));
  EXPECT_EQ(resumedBy(other, 600.0), std::vector<bool>{ false });

  AnimationTimeline noTick;
  noTick.receive(stateAt(10, 1));
  noTick.receive(stateAt(16, 1));
  EXPECT_EQ(resumedBy(noTick, 12.0), std::vector<bool>{ true });
}
