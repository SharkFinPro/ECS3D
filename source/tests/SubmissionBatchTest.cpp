#include <SubmissionBatch.h>

#include <objects/components/LightRenderer.h>
#include <objects/components/collisions/Terrain.h>
#include <VulkanEngine/components/renderingManager/ViewMask.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace {
  struct FakeRenderObject {
    int id = 0;
  };

  struct FakeSubmission {
    FakeRenderObject* object = nullptr;
    vke::ViewMask viewMask;
    bool pickable = false;
  };

  using Entry = PreparedEntry<FakeRenderObject, vke::ViewMask>;
  using Submitted = std::vector<std::pair<std::size_t, FakeRenderObject*>>;

  Entry ordinary(FakeRenderObject& object, const uint32_t viewBits)
  {
    Entry entry;
    entry.object = &object;
    entry.views = vke::ViewMask::fromBits(viewBits);

    return entry;
  }

  Entry visited(const uint32_t viewBits)
  {
    Entry entry;
    entry.views = vke::ViewMask::fromBits(viewBits);
    entry.needsVisit = true;

    return entry;
  }

  struct Gathered {
    std::vector<FakeSubmission> submissions;
    std::vector<std::size_t> visits;
    Submitted submitted;

    // visitResults holds, by entry index, what a visit of that entry returns.
    void gather(const std::vector<Entry>& entries, const std::vector<FakeRenderObject*>& visitResults)
    {
      visits.clear();
      submitted.clear();

      gatherSubmissions(
        std::span{ entries }, submissions,
        [&](const std::size_t index) {
          visits.push_back(index);
          return visitResults[index];
        },
        [&](const std::size_t index, FakeRenderObject* const object) { submitted.emplace_back(index, object); });
    }

    [[nodiscard]] std::vector<FakeRenderObject*> objects() const
    {
      std::vector<FakeRenderObject*> result;

      for (const auto& submission : submissions)
      {
        result.push_back(submission.object);
      }

      return result;
    }
  };
}

TEST(SubmissionBatchTest, AnEntryWithNothingMoreToDoNeedsNoVisit)
{
  FakeRenderObject object;

  EXPECT_FALSE(entryNeedsVisit(RenderComponents{}, Entry{}, false, false));
  EXPECT_FALSE(entryNeedsVisit(RenderComponents{}, ordinary(object, 1u), false, false));
}

TEST(SubmissionBatchTest, EachReasonAloneNeedsAVisit)
{
  EXPECT_TRUE(entryNeedsVisit(RenderComponents{}, Entry{}, true, false));
  EXPECT_TRUE(entryNeedsVisit(RenderComponents{}, Entry{}, false, true));

  for (const auto flag : { &Entry::resolvesModel, &Entry::highlighted, &Entry::rendersCollider })
  {
    Entry entry;
    entry.*flag = true;

    EXPECT_TRUE(entryNeedsVisit(RenderComponents{}, entry, false, false));
  }

  LightRenderer light;
  RenderComponents lit;
  lit.lightRenderer = &light;
  EXPECT_TRUE(entryNeedsVisit(lit, Entry{}, false, false));

  Terrain terrain;
  RenderComponents ground;
  ground.terrain = &terrain;
  EXPECT_TRUE(entryNeedsVisit(ground, Entry{}, false, false));
}

TEST(SubmissionBatchTest, MixedEntriesAreSubmittedInEntryOrder)
{
  std::vector<FakeRenderObject> objects(4);
  const std::vector<Entry> entries{ ordinary(objects[0], 1u), visited(2u), Entry{}, visited(4u),
                                    ordinary(objects[3], 8u) };

  Gathered gathered;
  gathered.gather(entries, { nullptr, &objects[1], nullptr, nullptr, nullptr });

  EXPECT_EQ(gathered.objects(), (std::vector<FakeRenderObject*>{ &objects[0], &objects[1], &objects[3] }));
  EXPECT_EQ(gathered.visits, (std::vector<std::size_t>{ 1, 3 }));
  EXPECT_EQ(gathered.submitted, (Submitted{ { 0, &objects[0] }, { 1, &objects[1] }, { 4, &objects[3] } }));

  ASSERT_EQ(gathered.submissions.size(), 3u);
  EXPECT_EQ(gathered.submissions[0].viewMask, vke::ViewMask::fromBits(1u));
  EXPECT_EQ(gathered.submissions[1].viewMask, vke::ViewMask::fromBits(2u));
  EXPECT_EQ(gathered.submissions[2].viewMask, vke::ViewMask::fromBits(8u));

  for (const auto& submission : gathered.submissions)
  {
    EXPECT_TRUE(submission.pickable);
  }
}

TEST(SubmissionBatchTest, AVisitedEntrySubmitsWhatTheVisitReturned)
{
  FakeRenderObject prepared;
  FakeRenderObject returned;

  auto entry = ordinary(prepared, 1u);
  entry.needsVisit = true;

  Gathered gathered;
  gathered.gather({ entry }, { &returned });
  EXPECT_EQ(gathered.objects(), std::vector<FakeRenderObject*>{ &returned });

  gathered.gather({ entry }, { nullptr });
  EXPECT_EQ(gathered.visits, std::vector<std::size_t>{ 0 });
  EXPECT_TRUE(gathered.submissions.empty());
  EXPECT_TRUE(gathered.submitted.empty());
}

TEST(SubmissionBatchTest, ASecondGatherReplacesTheFirst)
{
  std::vector<FakeRenderObject> objects(3);

  Gathered gathered;
  gathered.gather({ ordinary(objects[0], 1u), ordinary(objects[1], 1u) }, {});
  ASSERT_EQ(gathered.submissions.size(), 2u);

  gathered.gather({ ordinary(objects[2], 1u) }, {});
  EXPECT_EQ(gathered.objects(), std::vector<FakeRenderObject*>{ &objects[2] });
  EXPECT_TRUE(gathered.visits.empty());
}

TEST(SubmissionBatchTest, ManyEntriesMatchAPlainLoop)
{
  constexpr std::size_t count = 500;

  std::mt19937 random(1234);
  std::vector<FakeRenderObject> objects(count);
  std::vector<FakeRenderObject*> visitResults(count, nullptr);
  std::vector<Entry> entries;

  std::vector<std::size_t> expectedVisits;
  Submitted expected;
  std::vector<uint32_t> expectedViews;

  for (std::size_t i = 0; i < count; ++i)
  {
    const auto kind = random() % 4;
    const auto viewBits = static_cast<uint32_t>(random());

    if (kind == 0)
    {
      entries.emplace_back();
      continue;
    }

    if (kind == 1)
    {
      entries.push_back(ordinary(objects[i], viewBits));
    }
    else
    {
      entries.push_back(visited(viewBits));
      visitResults[i] = kind == 2 ? &objects[i] : nullptr;
      expectedVisits.push_back(i);
    }

    if (kind != 3)
    {
      expected.emplace_back(i, &objects[i]);
      expectedViews.push_back(viewBits);
    }
  }

  Gathered gathered;
  gathered.gather(entries, visitResults);

  EXPECT_EQ(gathered.visits, expectedVisits);
  EXPECT_EQ(gathered.submitted, expected);
  ASSERT_EQ(gathered.submissions.size(), expected.size());

  for (std::size_t i = 0; i < expected.size(); ++i)
  {
    EXPECT_EQ(gathered.submissions[i].object, expected[i].second);
    EXPECT_EQ(gathered.submissions[i].viewMask.getBits(), expectedViews[i]);
    EXPECT_TRUE(gathered.submissions[i].pickable);
  }
}
