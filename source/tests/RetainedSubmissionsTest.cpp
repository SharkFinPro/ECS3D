#include <RetainedSubmissions.h>

#include <VulkanEngine/components/renderingManager/ViewMask.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace {
  struct FakeObject : std::enable_shared_from_this<FakeObject> {
    int id = 0;
  };

  struct FakeSubmission {
    FakeObject* object = nullptr;
    vke::ViewMask viewMask;
  };

  struct FakeBatched {
    std::shared_ptr<FakeObject> object;
    vke::ViewMask viewMask;
  };

  // Counts calls, never reuses a handle, and fails the test on one it does not hold.
  class FakeBatch {
  public:
    struct Entry {
      uint64_t stamp = 0;
    };

    std::vector<Entry> add(const std::span<const FakeBatched> submissions)
    {
      ++adds;
      std::vector<Entry> added;

      for (const auto& submission : submissions)
      {
        held.emplace(++m_stamp, submission);
        added.push_back({ m_stamp });
      }

      return added;
    }

    void remove(const Entry entry)
    {
      ++removes;
      EXPECT_EQ(held.erase(entry.stamp), 1u) << "removed an entry the batch does not hold";
    }

    void clear()
    {
      ++clears;
      held.clear();
    }

    [[nodiscard]] std::size_t size() const { return held.size(); }

    [[nodiscard]] std::size_t calls() const { return adds + removes + clears; }

    std::map<uint64_t, FakeBatched> held;
    std::size_t adds = 0;
    std::size_t removes = 0;
    std::size_t clears = 0;

  private:
    uint64_t m_stamp = 0;
  };

  struct MakeFakeBatched {
    FakeBatched operator()(const FakeSubmission& submission) const
    {
      return { submission.object->shared_from_this(), submission.viewMask };
    }
  };

  using Retained = RetainedSubmissions<FakeSubmission, FakeBatch, MakeFakeBatched>;
  using Objects = std::vector<std::shared_ptr<FakeObject>>;
  using Counted = std::vector<std::pair<const FakeObject*, uint32_t>>;

  constexpr auto settled = static_cast<uint32_t>(PromotionPolicy::settledFrames);

  Objects makeObjects(const std::size_t count)
  {
    Objects objects;

    for (std::size_t i = 0; i < count; ++i)
    {
      objects.push_back(std::make_shared<FakeObject>());
    }

    return objects;
  }

  std::vector<FakeSubmission> submissionsOf(const Objects& objects)
  {
    std::vector<FakeSubmission> submissions;

    for (const auto& object : objects)
    {
      submissions.push_back({ object.get(), vke::ViewMask::fromBits(1u) });
    }

    return submissions;
  }

  void rebuild(Retained& retained, const std::vector<FakeSubmission>& submissions)
  {
    retained.sync(submissions, { .rebuilt = true, .patched = {} });
  }

  void hold(Retained& retained, const std::vector<FakeSubmission>& submissions, const uint32_t frames)
  {
    for (uint32_t i = 0; i < frames; ++i)
    {
      retained.sync(submissions, {});
    }
  }

  void expectSplit(const Retained& retained, const std::vector<FakeSubmission>& submissions)
  {
    Counted found;
    Counted expected;

    for (const auto& [stamp, entry] : retained.batch()->held)
    {
      found.emplace_back(entry.object.get(), entry.viewMask.getBits());
    }

    for (const auto& submission : retained.tail())
    {
      found.emplace_back(submission.object, submission.viewMask.getBits());
    }

    for (const auto& submission : submissions)
    {
      expected.emplace_back(submission.object, submission.viewMask.getBits());
    }

    std::ranges::sort(found);
    std::ranges::sort(expected);
    EXPECT_EQ(found, expected);
  }

  // Submissions edited at random the way SubmissionBatch reports edits: patches in place, or a rebuilt array. It goes
  // through quiet, sparsely edited, busy and burst stretches, so that every way the batch changes comes up.
  class RandomScene {
  public:
    static constexpr uint32_t stretch = 3 * settled;

    // Returns whether it reset retained first.
    bool frame(Retained& retained)
    {
      const auto kind = (m_frame / stretch) % 4;
      const bool secondRound = m_frame / (4 * stretch) % 2 == 1;
      const auto into = m_frame++ % stretch;
      // Every other round, the burst meets batching that has not been given up.
      const bool resets = kind == 3 && into == 0 && secondRound;

      if (resets)
      {
        retained.reset();
      }

      if (kind == 1 && into % 40 == 0)
      {
        change(retained);
      }
      else if (kind == 2)
      {
        change(retained);
      }
      else if (kind == 3 && into == 0)
      {
        burst();
        rebuild(retained, m_submissions);
      }
      else
      {
        retained.sync(m_submissions, {});
      }

      return resets;
    }

    [[nodiscard]] const std::vector<FakeSubmission>& submissions() const { return m_submissions; }

  private:
    FakeSubmission any()
    {
      return { m_objects[m_random() % m_objects.size()].get(), vke::ViewMask::fromBits(1u + m_random() % 2) };
    }

    void change(Retained& retained)
    {
      if (m_random() % 2 == 0 && !m_submissions.empty())
      {
        patch(retained);
        return;
      }

      edit();
      rebuild(retained, m_submissions);
    }

    void patch(Retained& retained)
    {
      std::vector<uint32_t> patched;

      for (int i = 0; i < 3; ++i)
      {
        const auto index = static_cast<uint32_t>(m_random() % m_submissions.size());
        m_submissions[index] = any();
        patched.push_back(index);
      }

      retained.sync(m_submissions, { .rebuilt = false, .patched = patched });
    }

    [[nodiscard]] std::ptrdiff_t place()
    {
      return static_cast<std::ptrdiff_t>(m_random() % (m_submissions.size() + 1));
    }

    void edit()
    {
      for (int i = 0; i < 4; ++i)
      {
        const auto kind = m_random() % 3;

        if (kind == 0 || m_submissions.size() < 10)
        {
          m_submissions.insert(m_submissions.begin() + place(), any());
          continue;
        }

        const auto index = static_cast<std::ptrdiff_t>(m_random() % m_submissions.size());
        const auto moved = m_submissions[index];
        m_submissions.erase(m_submissions.begin() + index);

        if (kind == 1)
        {
          m_submissions.insert(m_submissions.begin() + place(), moved);
        }
      }
    }

    // Down to a few, then more than a tail may hold.
    void burst()
    {
      m_submissions.resize(std::min<std::size_t>(m_submissions.size(), 50));

      for (int i = 0; i < 600; ++i)
      {
        m_submissions.insert(m_submissions.begin() + place(), any());
      }
    }

    std::mt19937 m_random{ 4321 };
    Objects m_objects = makeObjects(900);
    std::vector<FakeSubmission> m_submissions;
    uint32_t m_frame = 0;
  };

  // The frames among the next count in which the batch was edited, where step(frame) runs one.
  template <typename Step>
  std::vector<uint32_t> editedFrames(const Retained& retained, const uint32_t count, Step&& step)
  {
    std::vector<uint32_t> frames;

    for (uint32_t frame = 0; frame < count; ++frame)
    {
      const auto calls = retained.batch()->calls();
      step(frame);

      if (retained.batch()->calls() != calls)
      {
        frames.push_back(frame);
      }
    }

    return frames;
  }

  // Removes one of 500 batched objects every period frames, 30 times, and returns how often the batch was cleared.
  std::size_t clearsFromRemovals(const uint32_t period)
  {
    const auto objects = makeObjects(500);
    auto submissions = submissionsOf(objects);
    Retained retained;
    rebuild(retained, submissions);

    for (uint32_t frame = 0; frame < 30 * period; ++frame)
    {
      if (frame % period == 0)
      {
        submissions.pop_back();
        rebuild(retained, submissions);
      }
      else
      {
        retained.sync(submissions, {});
      }
    }

    expectSplit(retained, submissions);

    return retained.batch()->clears;
  }
}

TEST(RetainedSubmissionsTest, BatchAndTailAlwaysHoldExactlyTheSubmissions)
{
  RandomScene scene;
  Retained retained;
  const auto& batch = *retained.batch();
  std::size_t addsAtOnce = 0;
  std::size_t addsAfterAClear = 0;
  std::size_t partialAdds = 0;
  std::size_t giveUps = 0;
  uint32_t sinceClear = settled;
  uint32_t sinceAdd = settled;
  bool gaveUp = false;

  for (uint32_t frame = 0; frame < 8 * RandomScene::stretch; ++frame)
  {
    SCOPED_TRACE(frame);
    const auto adds = batch.adds;
    const auto clears = batch.clears;

    const bool reset = scene.frame(retained);
    expectSplit(retained, scene.submissions());
    ASSERT_FALSE(HasFailure());

    const bool givenUp = !reset && batch.clears != clears;
    giveUps += givenUp ? 1 : 0;
    gaveUp = !reset && (gaveUp || givenUp);
    sinceClear = reset ? settled : givenUp ? 0 : sinceClear + 1;
    sinceAdd = reset ? settled : sinceAdd + 1;

    if (sinceClear < settled)
    {
      ASSERT_EQ(batch.size(), 0u);
    }

    if (batch.adds != adds)
    {
      if (gaveUp)
      {
        // Only the spaced adds are left.
        ASSERT_GE(sinceAdd, settled);
        ++addsAfterAClear;
      }
      else
      {
        addsAtOnce += reset ? 1 : 0;
      }

      partialAdds += retained.tail().empty() ? 0 : 1;
      sinceAdd = 0;
    }
  }

  EXPECT_GT(addsAtOnce, 0u);
  EXPECT_GT(addsAfterAClear, 0u);
  EXPECT_GT(partialAdds, 0u);
  EXPECT_GT(giveUps, 0u);
  EXPECT_GT(batch.removes, 0u);
}

TEST(RetainedSubmissionsTest, WhatKeepsChangingStaysOutOnceTheBatchWasGivenUp)
{
  constexpr uint32_t churning = 80;
  constexpr uint32_t period = 16;
  const auto objects = makeObjects(2000);
  auto submissions = submissionsOf(objects);
  Retained retained;
  rebuild(retained, submissions);

  const auto edited = editedFrames(retained, 10 * settled, [&](const uint32_t frame) {
    std::vector<uint32_t> patched;

    // Each of them changes its view mask every period frames, a few of them in each frame.
    for (uint32_t i = frame % period; i < churning; i += period)
    {
      const uint32_t index = 25 * i;
      submissions[index].viewMask = vke::ViewMask::fromBits(3u - submissions[index].viewMask.getBits());
      patched.push_back(index);
    }

    retained.sync(submissions, { .rebuilt = false, .patched = patched });

    if (frame > 2 * settled)
    {
      ASSERT_EQ(retained.batch()->size(), objects.size() - churning) << frame;
    }
  });

  // The first add, the nine frames of removals that give the batch up, and the add of what held still.
  EXPECT_LE(edited.size(), 11u);
  EXPECT_EQ(retained.batch()->clears, 1u);
  EXPECT_EQ(retained.batch()->adds, 2u);
  EXPECT_EQ(retained.tail().size(), churning);
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, RemovalsFarApartKeepTheBatchAndCloseOnesGiveItUp)
{
  EXPECT_EQ(clearsFromRemovals(20), 0u);

  for (const uint32_t period : { 2u, 3u, 4u })
  {
    EXPECT_EQ(clearsFromRemovals(period), 1u) << period;
  }
}

TEST(RetainedSubmissionsTest, ASceneThatReplacesEverythingStartsAfresh)
{
  const auto objects = makeObjects(1000);
  const auto other = makeObjects(1000);
  auto submissions = submissionsOf(objects);
  Retained retained;
  rebuild(retained, submissions);

  for (int frame = 0; frame < 9; ++frame)
  {
    submissions.pop_back();
    rebuild(retained, submissions);
  }

  ASSERT_EQ(retained.batch()->clears, 1u);

  // One object staying is enough to remain the same scene, as is every one of them changing its view mask.
  const auto kept = submissions.front();
  submissions = submissionsOf(other);
  submissions.front() = kept;
  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->size(), 0u);

  for (auto& submission : submissions)
  {
    submission.viewMask = vke::ViewMask::fromBits(2u);
  }

  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->size(), 0u);

  submissions = submissionsOf(objects);
  submissions.erase(submissions.begin());
  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->size(), submissions.size());
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, AnObjectSettlesWhileOthersKeepJoining)
{
  const auto objects = makeObjects(200);
  auto submissions = submissionsOf({ objects.front() });
  Retained retained;
  rebuild(retained, submissions);

  for (uint32_t frame = 1; frame <= settled; ++frame)
  {
    if (frame % 5 == 0)
    {
      submissions.push_back({ objects[frame / 5].get(), vke::ViewMask::fromBits(1u) });
      rebuild(retained, submissions);
    }
    else
    {
      retained.sync(submissions, {});
    }
  }

  ASSERT_EQ(retained.batch()->size(), 1u);
  EXPECT_EQ(retained.batch()->held.begin()->second.object, objects.front());
  EXPECT_EQ(retained.tail().size(), submissions.size() - 1);
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, YoungOnesStayBehindAndSettledOnesAreAddedRarely)
{
  const auto objects = makeObjects(30);
  auto submissions = submissionsOf({ objects.begin(), objects.begin() + 10 });
  Retained retained;

  const auto edited = editedFrames(retained, 3 * settled, [&](const uint32_t frame) {
    if (frame == 0 || frame == 100 || frame == settled + 1)
    {
      const auto count = static_cast<std::ptrdiff_t>(frame == 0 ? 10 : frame == 100 ? 20 : 30);
      submissions = submissionsOf({ objects.begin(), objects.begin() + count });
      rebuild(retained, submissions);
    }
    else
    {
      retained.sync(submissions, {});
    }

    if (frame == settled)
    {
      EXPECT_EQ(retained.batch()->size(), 10u);
      EXPECT_EQ(retained.tail().size(), 10u);
    }
  });

  // The second ten were old enough at 100 frames after the first add, and wait until the next is allowed.
  EXPECT_EQ(edited, (std::vector<uint32_t>{ settled, 2 * settled }));
  EXPECT_EQ(retained.batch()->size(), 20u);
  EXPECT_EQ(retained.tail().size(), 10u);
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, RemovalsFrameAfterFrameGiveTheBatchUp)
{
  const auto objects = makeObjects(2000);
  auto submissions = submissionsOf(objects);
  Retained retained;
  rebuild(retained, submissions);

  const auto edited = editedFrames(retained, 1000, [&](const uint32_t) {
    submissions.pop_back();
    rebuild(retained, submissions);
  });

  // Four rounds, each nine frames of removals before the clear, and an add after each hold but the last.
  EXPECT_EQ(retained.batch()->clears, 4u);
  EXPECT_EQ(retained.batch()->adds, 4u);
  EXPECT_LE(edited.size(), 40u);
  EXPECT_EQ(retained.tail().size(), submissions.size());
  expectSplit(retained, submissions);

  hold(retained, submissions, settled);
  EXPECT_EQ(retained.batch()->size(), submissions.size());
  EXPECT_TRUE(retained.tail().empty());
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, AFrameWithNoChangeOrAnEqualRebuildCallsNothingOnTheBatch)
{
  const auto objects = makeObjects(400);
  const auto submissions = submissionsOf(objects);
  Retained retained;

  rebuild(retained, submissions);
  ASSERT_EQ(retained.batch()->calls(), 1u);

  hold(retained, submissions, 2 * settled);
  rebuild(retained, submissions);

  const std::vector<uint32_t> equal{ 3, 3, 200 };
  retained.sync(submissions, { .rebuilt = false, .patched = equal });

  EXPECT_EQ(retained.batch()->calls(), 1u);
  EXPECT_TRUE(retained.tail().empty());
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, ABigSceneOrABigTailIsPromotedAtOnce)
{
  const auto objects = makeObjects(2000);
  auto submissions = submissionsOf({ objects.begin(), objects.begin() + 1000 });
  Retained retained;

  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->adds, 1u);
  EXPECT_EQ(retained.batch()->size(), 1000u);

  const auto limit = PromotionPolicy::tailLimit + 1000 / PromotionPolicy::tailBatchDivisor;
  const auto more = submissionsOf({ objects.begin() + 1000, objects.end() });

  submissions.insert(submissions.end(), more.begin(), more.begin() + static_cast<std::ptrdiff_t>(limit));
  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->adds, 1u);
  EXPECT_EQ(retained.tail().size(), limit);

  submissions.push_back(more[limit]);
  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->adds, 2u);
  EXPECT_TRUE(retained.tail().empty());
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, ShortLivedObjectsNeverTouchTheBatch)
{
  const auto scenery = makeObjects(1000);
  const auto settledScene = submissionsOf(scenery);
  Retained retained;
  rebuild(retained, settledScene);

  auto withShots = settledScene;
  Objects shots;

  for (int frame = 0; frame < 300; ++frame)
  {
    // One appears in front of the scene every tenth frame and lives for fifteen.
    if (frame % 10 == 0)
    {
      shots.push_back(std::make_shared<FakeObject>());
      withShots.insert(withShots.begin(), { shots.back().get(), vke::ViewMask::fromBits(1u) });
      rebuild(retained, withShots);
    }
    else if (frame % 10 == 5 && frame > 10)
    {
      withShots.erase(withShots.end() - static_cast<std::ptrdiff_t>(settledScene.size()) - 1);
      rebuild(retained, withShots);
    }
    else
    {
      retained.sync(withShots, {});
    }

    ASSERT_EQ(retained.batch()->calls(), 1u) << frame;
  }

  expectSplit(retained, withShots);
  ASSERT_FALSE(retained.tail().empty());

  hold(retained, withShots, settled);
  EXPECT_EQ(retained.batch()->adds, 2u);
  EXPECT_EQ(retained.batch()->calls(), 2u);
  EXPECT_TRUE(retained.tail().empty());
  expectSplit(retained, withShots);
}

TEST(RetainedSubmissionsTest, RemovingOneBatchedObjectIsOneRemove)
{
  const auto objects = makeObjects(500);
  auto submissions = submissionsOf(objects);
  Retained retained;
  rebuild(retained, submissions);

  submissions.erase(submissions.begin() + 100);
  rebuild(retained, submissions);
  hold(retained, submissions, 2 * settled);

  EXPECT_EQ(retained.batch()->removes, 1u);
  EXPECT_EQ(retained.batch()->calls(), 2u);
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, TheBatchSharesNothingRemovedReplacedOrReset)
{
  auto objects = makeObjects(300);
  auto submissions = submissionsOf(objects);
  Retained retained;
  rebuild(retained, submissions);

  const std::weak_ptr removed = objects[0];
  const std::weak_ptr replaced = objects[1];
  const std::weak_ptr reset = objects[2];

  objects[0].reset();
  submissions.erase(submissions.begin());
  rebuild(retained, submissions);
  EXPECT_TRUE(removed.expired());

  const auto replacement = std::make_shared<FakeObject>();
  objects[1] = replacement;
  submissions[0].object = replacement.get();
  const std::vector<uint32_t> first{ 0 };
  retained.sync(submissions, { .rebuilt = false, .patched = first });
  EXPECT_TRUE(replaced.expired());
  expectSplit(retained, submissions);

  objects[2].reset();
  EXPECT_FALSE(reset.expired());
  retained.reset();
  EXPECT_TRUE(reset.expired());
}

TEST(RetainedSubmissionsTest, ResetClearsOnceAndTheNextSyncMatchesEverything)
{
  const auto objects = makeObjects(400);
  const auto submissions = submissionsOf(objects);
  Retained retained;
  retained.reset();
  rebuild(retained, submissions);

  retained.reset();
  retained.reset();
  EXPECT_EQ(retained.batch()->clears, 1u);
  EXPECT_EQ(retained.batch()->size(), 0u);
  EXPECT_TRUE(retained.tail().empty());

  // Changes read before the reset say nothing about what it emptied.
  retained.sync(submissions, {});
  EXPECT_EQ(retained.batch()->size(), 400u);
  expectSplit(retained, submissions);
}

TEST(RetainedSubmissionsTest, AnObjectSubmittedTwiceHasTwoEntries)
{
  const auto objects = makeObjects(300);
  auto submissions = submissionsOf(objects);
  submissions.push_back(submissions.front());
  Retained retained;
  rebuild(retained, submissions);
  expectSplit(retained, submissions);

  submissions.erase(submissions.begin());
  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->removes, 1u);
  expectSplit(retained, submissions);

  submissions.pop_back();
  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->removes, 2u);
  expectSplit(retained, submissions);
}
