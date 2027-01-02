#include <gtest/gtest.h>

#include "ClipPreviewClock.h"

#include <limits>
#include <optional>
#include <uuid.h>

namespace {
  ClipPreviewClock twoSeconds()
  {
    ClipPreviewClock clock;
    clock.setDuration(2.0f);

    return clock;
  }
}

TEST(ClipPreviewClockTest, StartsPausedAtZeroWithLoopOn)
{
  auto clock = twoSeconds();

  EXPECT_FALSE(clock.playing());
  EXPECT_TRUE(clock.loop());

  clock.advance(0.5f);
  EXPECT_FLOAT_EQ(clock.seconds(), 0.0f);

  clock.play();
  clock.advance(0.5f);
  EXPECT_FLOAT_EQ(clock.seconds(), 0.5f);
  EXPECT_FLOAT_EQ(clock.phase(), 0.25f);

  clock.toggle();
  clock.advance(0.5f);
  EXPECT_FLOAT_EQ(clock.seconds(), 0.5f);

  clock.toggle();
  EXPECT_TRUE(clock.playing());
}

TEST(ClipPreviewClockTest, ALoopWrapsAlsoPastWholeLengthsAndBackward)
{
  auto clock = twoSeconds();
  clock.play();

  clock.advance(7.5f);
  EXPECT_NEAR(clock.seconds(), 1.5f, 1e-5f);
  EXPECT_TRUE(clock.playing());

  clock.advance(5.0f, -1.0f);
  EXPECT_NEAR(clock.seconds(), 0.5f, 1e-5f);
  EXPECT_TRUE(clock.playing());
}

TEST(ClipPreviewClockTest, WithoutALoopItStopsAtTheEndAndShowsIt)
{
  auto clock = twoSeconds();
  clock.setLoop(false);
  clock.play();

  clock.advance(5.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 2.0f);
  EXPECT_FLOAT_EQ(clock.phase(), 1.0f);
  EXPECT_FALSE(clock.playing());

  clock.play();
  EXPECT_FLOAT_EQ(clock.seconds(), 0.0f);

  clock.play(-1.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 2.0f);

  clock.advance(5.0f, -1.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 0.0f);
  EXPECT_FALSE(clock.playing());
}

TEST(ClipPreviewClockTest, ScrubbingClampsPausesAndIgnoresWhatIsNotFinite)
{
  auto clock = twoSeconds();
  clock.play();

  clock.scrub(1.25f);
  EXPECT_FLOAT_EQ(clock.seconds(), 1.25f);
  EXPECT_FALSE(clock.playing());

  clock.scrub(std::numeric_limits<float>::quiet_NaN());
  clock.scrub(std::numeric_limits<float>::infinity());
  EXPECT_FLOAT_EQ(clock.seconds(), 1.25f);

  clock.scrub(9.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 2.0f);
  clock.scrub(-9.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 0.0f);
}

TEST(ClipPreviewClockTest, ANewDurationClampsTheTimeAndZeroHasPhaseZero)
{
  auto clock = twoSeconds();
  clock.scrub(1.5f);

  clock.setDuration(1.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 1.0f);

  clock.setDuration(0.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 0.0f);
  EXPECT_FLOAT_EQ(clock.phase(), 0.0f);

  clock.play();
  clock.advance(1.0f);
  EXPECT_FLOAT_EQ(clock.seconds(), 0.0f);
}

TEST(ClipPreviewClockTest, RewindGoesBackToTheStartPaused)
{
  auto clock = twoSeconds();
  clock.play();
  clock.advance(1.0f);

  clock.rewind();

  EXPECT_FLOAT_EQ(clock.seconds(), 0.0f);
  EXPECT_FALSE(clock.playing());
}

TEST(ClipPreviewClockTest, AClipSelectedAgainStartsPausedAtZeroWithLoopOn)
{
  const auto clip = uuids::uuid::from_string("01234567-89ab-4def-8123-456789abcdef").value();
  const auto other = uuids::uuid::from_string("11234567-89ab-4def-8123-456789abcdef").value();

  for (const auto& between : { std::optional<uuids::uuid>(other), std::optional<uuids::uuid>() })
  {
    SelectedClipClock selected;
    selected.select(clip);
    selected.clock().setDuration(2.0f);
    selected.clock().setLoop(false);
    selected.clock().play();
    selected.clock().advance(0.5f);

    // The same selection keeps it.
    selected.select(clip);
    EXPECT_TRUE(selected.clock().playing());
    EXPECT_FALSE(selected.clock().loop());
    EXPECT_FLOAT_EQ(selected.clock().seconds(), 0.5f);

    selected.select(between);
    selected.select(clip);
    selected.clock().setDuration(2.0f);
    EXPECT_FALSE(selected.clock().playing());
    EXPECT_TRUE(selected.clock().loop());
    EXPECT_FLOAT_EQ(selected.clock().seconds(), 0.0f);
  }
}
