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

  constexpr uint32_t settled = Retained::settledFrames;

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

  // Submissions edited at random the way SubmissionBatch reports edits: patches in place, or a rebuilt array.
  class RandomScene {
  public:
    void frame(Retained& retained)
    {
      const auto kind = m_random() % 10;

      // A quiet stretch every hundred frames, for the tail to be promoted into the batch.
      if (m_frame++ % 100 >= 50 || kind < 3)
      {
        retained.sync(m_submissions, {});
      }
      else if (kind < 7 && !m_submissions.empty())
      {
        patch(retained);
      }
      else
      {
        edit();
        rebuild(retained, m_submissions);
      }
    }

    [[nodiscard]] const std::vector<FakeSubmission>& submissions() const { return m_submissions; }

  private:
    FakeSubmission any()
    {
      return { m_objects[m_random() % m_objects.size()].get(), vke::ViewMask::fromBits(1u + m_random() % 2) };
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

    std::mt19937 m_random{ 4321 };
    Objects m_objects = makeObjects(60);
    std::vector<FakeSubmission> m_submissions;
    uint32_t m_frame = 0;
  };
}

TEST(RetainedSubmissionsTest, BatchAndTailAlwaysHoldExactlyTheSubmissions)
{
  RandomScene scene;
  Retained retained;

  for (int frame = 0; frame < 600; ++frame)
  {
    SCOPED_TRACE(frame);
    scene.frame(retained);
    expectSplit(retained, scene.submissions());
  }

  EXPECT_GT(retained.batch()->adds, 3u);
  EXPECT_GT(retained.batch()->removes, 50u);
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

TEST(RetainedSubmissionsTest, ASmallSceneIsPromotedOnceItSettles)
{
  const auto objects = makeObjects(8);
  const auto submissions = submissionsOf(objects);
  Retained retained;

  rebuild(retained, submissions);
  hold(retained, submissions, settled - 1);
  EXPECT_EQ(retained.batch()->calls(), 0u);
  EXPECT_EQ(retained.tail().size(), 8u);

  hold(retained, submissions, 1);
  EXPECT_EQ(retained.batch()->adds, 1u);
  EXPECT_EQ(retained.batch()->size(), 8u);
  EXPECT_TRUE(retained.tail().empty());
}

TEST(RetainedSubmissionsTest, ABigSceneOrABigTailIsPromotedAtOnce)
{
  const auto objects = makeObjects(2000);
  auto submissions = submissionsOf({ objects.begin(), objects.begin() + 1000 });
  Retained retained;

  rebuild(retained, submissions);
  EXPECT_EQ(retained.batch()->adds, 1u);
  EXPECT_EQ(retained.batch()->size(), 1000u);

  const auto limit = Retained::tailLimit + 1000 / Retained::tailBatchDivisor;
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
