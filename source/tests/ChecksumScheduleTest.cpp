#include <gtest/gtest.h>

#include "ChecksumSchedule.h"
#include "DriftDetector.h"

#include <chrono>
#include <vector>

using namespace std::chrono_literals;

namespace {
  const ChecksumSchedule::Time start{ 1000s };

  // The offsets, in half seconds from start, at which a schedule fed one edit per editedUntil polls is due.
  [[nodiscard]] std::vector<int> dueTimes(const int polls, const int editedUntil)
  {
    ChecksumSchedule schedule;
    std::vector<int> due;
    for (int i = 0; i < polls; ++i)
    {
      const auto now = start + i * 500ms;
      if (i <= editedUntil)
      {
        schedule.noteEdit(now);
      }

      if (schedule.poll(now))
      {
        due.push_back(i);
      }
    }

    return due;
  }
}

TEST(ChecksumSchedule, AQuietProjectSendsNothing)
{
  EXPECT_TRUE(dueTimes(100, -1).empty());
}

TEST(ChecksumSchedule, AnEditSendsTwoChecksumsTwoSecondsApart)
{
  EXPECT_EQ(dueTimes(100, 0), (std::vector{ 4, 8 }));
}

TEST(ChecksumSchedule, ConstantEditingStillSendsEveryTenSeconds)
{
  // Edits every half second up to 30 s: forced at 10 s, then 10 s after the next unsent edit, then the quiet pair.
  EXPECT_EQ(dueTimes(100, 60), (std::vector{ 20, 41, 62, 66 }));
}

TEST(ChecksumSchedule, AnEditRestartsTheSecondChecksum)
{
  ChecksumSchedule schedule;
  schedule.noteEdit(start);
  EXPECT_TRUE(schedule.poll(start + 2s));

  schedule.noteEdit(start + 3s);
  EXPECT_FALSE(schedule.poll(start + 4s));
  EXPECT_TRUE(schedule.poll(start + 5s));
  EXPECT_TRUE(schedule.poll(start + 7s));
  EXPECT_FALSE(schedule.poll(start + 60s));
}

TEST(SnapshotRequestLimiter, AnswersEachJoinedConnectionOncePerIntervalAndWarnsOnce)
{
  SnapshotRequestLimiter limiter;

  EXPECT_EQ(limiter.admit(1, false, start), (SnapshotRequestPlan{ false, false }));
  EXPECT_EQ(limiter.admit(1, true, start), (SnapshotRequestPlan{ true, false }));
  EXPECT_EQ(limiter.admit(1, true, start + 1s), (SnapshotRequestPlan{ false, true }));
  EXPECT_EQ(limiter.admit(1, true, start + 4s), (SnapshotRequestPlan{ false, false }));
  EXPECT_EQ(limiter.admit(2, true, start + 4s), (SnapshotRequestPlan{ true, false }));
  EXPECT_EQ(limiter.admit(1, true, start + 5s), (SnapshotRequestPlan{ true, false }));

  limiter.forget(1);
  EXPECT_EQ(limiter.admit(1, true, start + 6s), (SnapshotRequestPlan{ true, false }));
}

TEST(DriftDetector, AsksAfterTwoMismatchesInARow)
{
  DriftDetector detector;

  EXPECT_FALSE(detector.observe(1, 2));
  EXPECT_FALSE(detector.observe(1, 1));
  EXPECT_FALSE(detector.observe(1, 2));
  EXPECT_TRUE(detector.observe(1, 2));
}

TEST(DriftDetector, NeverAsksWhileAnEditIsUnsent)
{
  DriftDetector detector;

  for (int i = 0; i < 4; ++i)
  {
    detector.noteUnsentEdit();
    EXPECT_FALSE(detector.observe(1, 2)) << i;
  }

  EXPECT_TRUE(detector.observe(1, 2));
}

TEST(DriftDetector, ASnapshotStartsTheCountOver)
{
  DriftDetector detector;

  EXPECT_FALSE(detector.observe(1, 2));
  detector.noteSnapshot();
  EXPECT_FALSE(detector.observe(1, 2));
  EXPECT_TRUE(detector.observe(1, 2));
}

TEST(DriftDetector, StopsAskingWhenARequestedSnapshotDoesNotCureUntilAMatchOrAnotherSnapshot)
{
  DriftDetector detector;
  EXPECT_FALSE(detector.observe(1, 2));
  EXPECT_TRUE(detector.observe(1, 2));
  detector.noteSnapshot();

  for (int i = 0; i < 6; ++i)
  {
    EXPECT_FALSE(detector.observe(1, 2)) << i;
  }

  detector.noteSnapshot();
  EXPECT_FALSE(detector.observe(1, 2));
  EXPECT_TRUE(detector.observe(1, 2));

  detector.noteSnapshot();
  EXPECT_FALSE(detector.observe(3, 3));
  EXPECT_FALSE(detector.observe(1, 2));
  EXPECT_TRUE(detector.observe(1, 2));
}

TEST(DriftDetector, AnEditSentBetweenMismatchesStartsTheCountOver)
{
  DriftDetector detector;

  detector.noteEditsSent(1);
  EXPECT_FALSE(detector.observe(1, 2));
  detector.noteEditsSent(2);
  EXPECT_FALSE(detector.observe(1, 2));
  detector.noteEditsSent(2);
  EXPECT_TRUE(detector.observe(1, 2));
}
