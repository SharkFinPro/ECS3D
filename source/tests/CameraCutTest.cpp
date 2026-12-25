#include <gtest/gtest.h>

#include "CameraCut.h"

namespace {
  const uuids::uuid firstId = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const uuids::uuid secondId = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();
}

TEST(CameraCut, FreeFlyWithNothingShownIsNotACut)
{
  CameraCut tracker;

  EXPECT_FALSE(tracker.observe(std::nullopt));
  EXPECT_FALSE(tracker.observe(std::nullopt));
}

TEST(CameraCut, ChangingTheDrivingCameraCutsOnce)
{
  CameraCut tracker;

  EXPECT_TRUE(tracker.observe(firstId));
  EXPECT_FALSE(tracker.observe(firstId));
  EXPECT_TRUE(tracker.observe(secondId));
  EXPECT_TRUE(tracker.observe(std::nullopt));
  EXPECT_FALSE(tracker.observe(std::nullopt));
}

TEST(CameraCut, ReplacingTheSceneOrProjectCutsOnce)
{
  CameraCut tracker;
  tracker.showScene(firstId, firstId);

  EXPECT_TRUE(tracker.observe(std::nullopt));
  EXPECT_FALSE(tracker.observe(std::nullopt));

  tracker.showScene(firstId, secondId);
  EXPECT_TRUE(tracker.observe(std::nullopt));

  tracker.showScene(secondId, secondId);
  EXPECT_TRUE(tracker.observe(std::nullopt));

  // The same scene again, as after a resent snapshot.
  tracker.showScene(secondId, secondId);
  EXPECT_FALSE(tracker.observe(std::nullopt));
}
