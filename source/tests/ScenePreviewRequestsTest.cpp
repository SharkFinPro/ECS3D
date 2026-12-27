#include <gtest/gtest.h>

#include "NewUuid.h"
#include "ScenePreviewRequests.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace {
  using namespace std::chrono_literals;

  constexpr auto step = std::chrono::duration<float>(0.02f);
  const ScenePreviewRequests::TimePoint start{ std::chrono::seconds(100) };
  const auto sceneUUID = uuids::uuid::from_string("99999999-9999-9999-9999-999999999999").value();

  ScenePreviewRequest preview(const std::string& className, const std::optional<float> time = std::nullopt)
  {
    return { .scene = sceneUUID, .className = className, .on = true, .time = time };
  }

  ScenePreviewRequest off(const std::string& className)
  {
    return { .scene = sceneUUID, .className = className };
  }

  std::vector<int32_t> connections(const std::vector<ScenePreviewRequests::Held>& held)
  {
    std::vector<int32_t> ids;
    for (const auto& [connId, request] : held)
    {
      ids.push_back(connId);
    }

    return ids;
  }
}

TEST(ScenePreviewRequests, ANewRequestIsDueOnce)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));

  const auto due = requests.takeDue(start, step);
  ASSERT_EQ(connections(due), std::vector<int32_t>{ 1 });
  EXPECT_EQ(due.front().second.className, "Cycle");
  EXPECT_TRUE(requests.takeDue(start + 1s, step).empty());
}

TEST(ScenePreviewRequests, OnlyAChangedRequestIsDueAgain)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle", 0.5f));
  (void)requests.takeDue(start, step);

  requests.apply(1, preview("Cycle", 0.5f));
  EXPECT_TRUE(requests.takeDue(start + 1s, step).empty());

  requests.apply(1, preview("Cycle", 0.6f));
  EXPECT_EQ(requests.takeDue(start + 2s, step).size(), 1u);

  requests.apply(1, preview("Cycle"));
  EXPECT_EQ(requests.takeDue(start + 3s, step).size(), 1u);
}

TEST(ScenePreviewRequests, AConnectionRunsAtMostOncePerStepAndTheLatestRequestWins)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle", 0.1f));
  (void)requests.takeDue(start, step);

  requests.apply(1, preview("Cycle", 0.2f));
  EXPECT_TRUE(requests.takeDue(start + 5ms, step).empty());
  requests.apply(1, preview("Other", 0.3f));
  EXPECT_TRUE(requests.takeDue(start + 19ms, step).empty());

  const auto due = requests.takeDue(start + 21ms, step);
  ASSERT_EQ(due.size(), 1u);
  EXPECT_EQ(due.front().second.className, "Other");
  EXPECT_EQ(due.front().second.time, 0.3f);
}

TEST(ScenePreviewRequests, StoppingAndAskingAgainDoesNotRunSooner)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  (void)requests.takeDue(start, step);

  requests.apply(1, off("Cycle"));
  requests.apply(1, preview("Cycle"));

  EXPECT_TRUE(requests.takeDue(start + 5ms, step).empty());
  EXPECT_EQ(requests.takeDue(start + 21ms, step).size(), 1u);
}

TEST(ScenePreviewRequests, AnOffRemovesThePreview)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  requests.apply(1, off("Cycle"));

  requests.markAllDue();
  EXPECT_TRUE(requests.takeDue(start, step).empty());
  EXPECT_TRUE(requests.endAll().empty());
}

TEST(ScenePreviewRequests, AnEditMakesEveryHeldPreviewDue)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  requests.apply(2, preview("Other", 0.4f));
  (void)requests.takeDue(start, step);

  requests.markAllDue();

  EXPECT_EQ(connections(requests.takeDue(start + 1s, step)), (std::vector<int32_t>{ 1, 2 }));
}

TEST(ScenePreviewRequests, ARebuiltViewMakesOnlyItsOwnHeldPreviewDue)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  requests.apply(2, preview("Cycle"));
  (void)requests.takeDue(start, step);

  requests.markDue(2);
  EXPECT_EQ(connections(requests.takeDue(start + 1s, step)), std::vector<int32_t>{ 2 });

  requests.apply(1, off("Cycle"));
  requests.markDue(1);
  requests.markDue(3);
  EXPECT_TRUE(requests.takeDue(start + 2s, step).empty());
}

TEST(ScenePreviewRequests, EachConnectionLogsAFailureOnceUntilItSucceeds)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  requests.apply(2, preview("Cycle"));

  EXPECT_TRUE(requests.noteFailure(1));
  EXPECT_FALSE(requests.noteFailure(1));
  EXPECT_TRUE(requests.noteFailure(2));

  requests.noteSuccess(2);
  EXPECT_FALSE(requests.noteFailure(1));
  EXPECT_TRUE(requests.noteFailure(2));

  requests.apply(1, off("Cycle"));
  EXPECT_FALSE(requests.noteFailure(1));

  requests.forget(1);
  requests.apply(1, preview("Cycle"));
  EXPECT_TRUE(requests.noteFailure(1));
}

TEST(ScenePreviewRequests, ConnectionsAreIndependent)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  (void)requests.takeDue(start, step);

  requests.apply(2, preview("Cycle"));
  requests.apply(1, preview("Cycle", 0.5f));

  EXPECT_EQ(connections(requests.takeDue(start + 5ms, step)), std::vector<int32_t>{ 2 });
  requests.apply(2, off("Cycle"));
  EXPECT_EQ(connections(requests.takeDue(start + 25ms, step)), std::vector<int32_t>{ 1 });
}

TEST(ScenePreviewRequests, EndAllReturnsEveryHeldPreviewAndStopsIt)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  requests.apply(2, preview("Other"));

  const auto ended = requests.endAll();

  ASSERT_EQ(connections(ended), (std::vector<int32_t>{ 1, 2 }));
  EXPECT_EQ(ended.back().second.className, "Other");
  requests.markAllDue();
  EXPECT_TRUE(requests.takeDue(start, step).empty());
  EXPECT_TRUE(requests.endAll().empty());
}

TEST(ScenePreviewRequests, AForgottenConnectionHoldsNothing)
{
  ScenePreviewRequests requests;
  requests.apply(1, preview("Cycle"));
  requests.apply(2, preview("Cycle"));

  requests.forget(1);

  EXPECT_EQ(connections(requests.takeDue(start, step)), std::vector<int32_t>{ 2 });
}
