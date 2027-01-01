#ifndef RETAINEDSUBMISSIONSFIXTURES_H
#define RETAINEDSUBMISSIONSFIXTURES_H

#include <RetainedSubmissions.h>

#include <VulkanEngine/components/renderingManager/ViewMask.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace retainedSubmissionsFixtures {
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

  inline constexpr auto settled = static_cast<uint32_t>(PromotionPolicy::settledFrames);

  inline Objects makeObjects(const std::size_t count)
  {
    Objects objects;

    for (std::size_t i = 0; i < count; ++i)
    {
      objects.push_back(std::make_shared<FakeObject>());
    }

    return objects;
  }

  inline std::vector<FakeSubmission> submissionsOf(const Objects& objects)
  {
    std::vector<FakeSubmission> submissions;

    for (const auto& object : objects)
    {
      submissions.push_back({ object.get(), vke::ViewMask::fromBits(1u) });
    }

    return submissions;
  }

  inline void rebuild(Retained& retained, const std::vector<FakeSubmission>& submissions)
  {
    retained.sync(submissions, { .rebuilt = true, .patched = {} });
  }

  inline void hold(Retained& retained, const std::vector<FakeSubmission>& submissions, const uint32_t frames)
  {
    for (uint32_t i = 0; i < frames; ++i)
    {
      retained.sync(submissions, {});
    }
  }

  inline void expectSplit(const Retained& retained, const std::vector<FakeSubmission>& submissions)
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
}

#endif //RETAINEDSUBMISSIONSFIXTURES_H
