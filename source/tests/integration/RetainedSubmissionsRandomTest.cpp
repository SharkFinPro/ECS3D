#include "RetainedSubmissionsFixtures.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

namespace {
  using namespace retainedSubmissionsFixtures;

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

  // What the batch did over the frames of a RandomScene, checked against the rules for when it may be added to.
  class BatchHistory {
  public:
    explicit BatchHistory(const Retained& retained)
      : m_retained(retained)
    {}

    // After each frame; reset is whether the scene reset the batch in it.
    void check(const bool reset)
    {
      const auto& batch = *m_retained.batch();

      if (reset)
      {
        m_gaveUp = false;
        m_sinceClear = settled;
        m_sinceAdd = settled;
      }
      else
      {
        noteClear(batch.clears != m_clears);
        ++m_sinceAdd;
      }

      if (m_sinceClear < settled)
      {
        ASSERT_EQ(batch.size(), 0u);
      }

      if (batch.adds != m_adds)
      {
        checkAdd(reset);
      }

      m_adds = batch.adds;
      m_clears = batch.clears;
    }

    std::size_t addsAtOnce = 0;
    std::size_t addsAfterAClear = 0;
    std::size_t partialAdds = 0;
    std::size_t giveUps = 0;

  private:
    void noteClear(const bool cleared)
    {
      ++m_sinceClear;

      if (cleared)
      {
        ++giveUps;
        m_gaveUp = true;
        m_sinceClear = 0;
      }
    }

    void checkAdd(const bool reset)
    {
      if (m_gaveUp)
      {
        // Only the spaced adds are left.
        ASSERT_GE(m_sinceAdd, settled);
        ++addsAfterAClear;
      }
      else if (reset)
      {
        ++addsAtOnce;
      }

      partialAdds += m_retained.tail().empty() ? 0 : 1;
      m_sinceAdd = 0;
    }

    const Retained& m_retained;
    std::size_t m_adds = 0;
    std::size_t m_clears = 0;
    uint32_t m_sinceClear = settled;
    uint32_t m_sinceAdd = settled;
    bool m_gaveUp = false;
  };
}

TEST(RetainedSubmissionsLongTest, BatchAndTailAlwaysHoldExactlyTheSubmissions)
{
  RandomScene scene;
  Retained retained;
  BatchHistory history(retained);

  for (uint32_t frame = 0; frame < 8 * RandomScene::stretch; ++frame)
  {
    SCOPED_TRACE(frame);
    const bool reset = scene.frame(retained);
    expectSplit(retained, scene.submissions());
    history.check(reset);
    ASSERT_FALSE(HasFailure());
  }

  EXPECT_GT(history.addsAtOnce, 0u);
  EXPECT_GT(history.addsAfterAClear, 0u);
  EXPECT_GT(history.partialAdds, 0u);
  EXPECT_GT(history.giveUps, 0u);
  EXPECT_GT(retained.batch()->removes, 0u);
}
