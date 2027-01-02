#include <SubmissionBatch.h>

#include <objects/components/LightRenderer.h>
#include <objects/components/collisions/Terrain.h>
#include <VulkanEngine/components/renderingManager/ViewMask.h>

#include <gtest/gtest.h>

#include <algorithm>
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
  using Batch = SubmissionBatch<Entry, FakeSubmission>;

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
    Batch batch;
    std::vector<Entry> entries;
    std::vector<std::size_t> visits;

    // visitResults holds, by entry index, what a visit of that entry returns.
    auto visit(const std::vector<FakeRenderObject*>& visitResults)
    {
      visits.clear();

      return [this, &visitResults](const std::size_t index) {
        visits.push_back(index);
        return visitResults[index];
      };
    }

    void gatherAll(const std::vector<Entry>& all, const std::vector<FakeRenderObject*>& visitResults)
    {
      entries = all;
      batch.gatherAll(std::span{ entries }, visit(visitResults));
    }

    [[nodiscard]] std::vector<FakeRenderObject*> objects() const
    {
      std::vector<FakeRenderObject*> result;

      for (const auto& submission : batch.submissions())
      {
        result.push_back(submission.object);
      }

      return result;
    }
  };

  void expectSameSubmissions(const std::vector<FakeSubmission>& found, const std::vector<FakeSubmission>& expected)
  {
    ASSERT_EQ(found.size(), expected.size());

    for (std::size_t i = 0; i < found.size(); ++i)
    {
      EXPECT_EQ(found[i].object, expected[i].object);
      EXPECT_EQ(found[i].viewMask.getBits(), expected[i].viewMask.getBits());
      EXPECT_EQ(found[i].pickable, expected[i].pickable);
    }
  }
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

TEST(SubmissionBatchTest, AnEntryDrawnAsARigIsVisitedEveryFrameAndSubmitsNothing)
{
  // Only that there is one is looked at.
  const std::shared_ptr<vke::RiggedObject> noRig;
  FakeRenderObject object;

  Entry rig;
  rig.views = vke::ViewMask::fromBits(1u);
  rig.rig = &noRig;
  EXPECT_TRUE(entryNeedsVisit(RenderComponents{}, rig, false, false));
  rig.needsVisit = true;

  std::vector<Entry> entries{ rig, ordinary(object, 1u) };
  Batch batch;
  EntryRedoList redo;
  redo.redoAll(entries.size());
  batch.gatherAll(std::span{ entries }, [](const std::size_t) -> FakeRenderObject* { return nullptr; });
  redo.settle(std::span{ std::as_const(entries) });

  ASSERT_EQ(batch.submissions().size(), 1u);
  EXPECT_EQ(batch.submissions().front().object, &object);

  redo.redoChanged({});
  ASSERT_EQ(redo.indices().size(), 1u);
  EXPECT_EQ(redo.indices().front(), 0u);
}

TEST(SubmissionBatchTest, MixedEntriesAreSubmittedInEntryOrder)
{
  std::vector<FakeRenderObject> objects(4);
  const std::vector<Entry> entries{ ordinary(objects[0], 1u), visited(2u), Entry{}, visited(4u),
                                    ordinary(objects[3], 8u) };

  Gathered gathered;
  gathered.gatherAll(entries, { nullptr, &objects[1], nullptr, nullptr, nullptr });

  EXPECT_EQ(gathered.objects(), (std::vector<FakeRenderObject*>{ &objects[0], &objects[1], &objects[3] }));
  EXPECT_EQ(gathered.visits, (std::vector<std::size_t>{ 1, 3 }));
  EXPECT_EQ(gathered.entries[1].object, &objects[1]);
  EXPECT_EQ(gathered.entries[3].object, nullptr);

  expectSameSubmissions(gathered.batch.submissions(),
                        { { &objects[0], vke::ViewMask::fromBits(1u), true },
                          { &objects[1], vke::ViewMask::fromBits(2u), true },
                          { &objects[3], vke::ViewMask::fromBits(8u), true } });
}

TEST(SubmissionBatchTest, AVisitedEntrySubmitsWhatTheVisitReturned)
{
  FakeRenderObject prepared;
  FakeRenderObject returned;

  auto entry = ordinary(prepared, 1u);
  entry.needsVisit = true;

  Gathered gathered;
  gathered.gatherAll({ entry }, { &returned });
  EXPECT_EQ(gathered.objects(), std::vector<FakeRenderObject*>{ &returned });

  gathered.gatherAll({ entry }, { nullptr });
  EXPECT_EQ(gathered.visits, std::vector<std::size_t>{ 0 });
  EXPECT_TRUE(gathered.batch.submissions().empty());
}

TEST(SubmissionBatchTest, AGatherOfSomeEntriesPatchesAndRebuilds)
{
  std::vector<FakeRenderObject> objects(4);

  Gathered gathered;
  gathered.gatherAll({ ordinary(objects[0], 1u), ordinary(objects[1], 1u), Entry{} }, {});

  gathered.entries[1] = ordinary(objects[3], 2u);
  const std::vector<uint32_t> second{ 1 };
  gathered.batch.gather(std::span{ gathered.entries }, second, gathered.visit({}));
  EXPECT_EQ(gathered.objects(), (std::vector<FakeRenderObject*>{ &objects[0], &objects[3] }));

  gathered.entries[0] = Entry{};
  gathered.entries[2] = visited(4u);
  const std::vector<uint32_t> others{ 0, 2 };
  const std::vector<FakeRenderObject*> results{ nullptr, nullptr, &objects[2] };
  gathered.batch.gather(std::span{ gathered.entries }, others, gathered.visit(results));
  EXPECT_EQ(gathered.objects(), (std::vector<FakeRenderObject*>{ &objects[3], &objects[2] }));
  EXPECT_EQ(gathered.visits, std::vector<std::size_t>{ 2 });
}

TEST(SubmissionBatchTest, ReportsARebuildOrThePlacesThatHoldSomethingElse)
{
  std::vector<FakeRenderObject> objects(3);

  Gathered gathered;
  gathered.gatherAll({ ordinary(objects[0], 1u), ordinary(objects[1], 1u) }, {});

  const auto built = gathered.batch.takeChanges();
  EXPECT_TRUE(built.rebuilt);
  EXPECT_TRUE(built.patched.empty());

  const auto gather = [&gathered](const std::vector<uint32_t>& indices) {
    gathered.batch.gather(std::span{ gathered.entries }, indices, gathered.visit({}));
    return gathered.batch.takeChanges();
  };

  const auto equal = gather({ 0, 1 });
  EXPECT_FALSE(equal.rebuilt);
  EXPECT_TRUE(equal.patched.empty());

  gathered.entries[1] = ordinary(objects[2], 1u);
  const auto replaced = gather({ 0, 1 });
  EXPECT_FALSE(replaced.rebuilt);
  EXPECT_EQ(std::vector<uint32_t>(replaced.patched.begin(), replaced.patched.end()), std::vector<uint32_t>{ 1 });

  gathered.entries[0] = ordinary(objects[0], 2u);
  const auto masked = gather({ 0 });
  EXPECT_FALSE(masked.rebuilt);
  EXPECT_EQ(std::vector<uint32_t>(masked.patched.begin(), masked.patched.end()), std::vector<uint32_t>{ 0 });

  gathered.entries[0] = Entry{};
  EXPECT_TRUE(gather({ 0 }).rebuilt);

  const auto quiet = gather({});
  EXPECT_FALSE(quiet.rebuilt);
  EXPECT_TRUE(quiet.patched.empty());
}

namespace {
  // Entries that change at random from frame to frame, kept in a batch the way RenderSystem keeps one.
  class ChangingScene {
  public:
    void frame(const bool first)
    {
      const bool resized = m_random() % 20 == 0;

      if (resized)
      {
        m_truths.resize(30 + m_random() % 40);
      }

      const auto changed = change();

      if (first || resized)
      {
        m_redo.redoAll(m_truths.size());
      }
      else
      {
        m_redo.redoChanged(changed);
        ++m_partialFrames;
      }

      gather();
    }

    void expectMatchesAFreshGather()
    {
      std::vector<Entry> fresh;

      for (const auto& truth : m_truths)
      {
        fresh.push_back(prepare(truth));
      }

      Batch all;
      all.gatherAll(std::span{ fresh }, [this](const std::size_t index) { return visitResult(index); });
      expectSameSubmissions(m_kept.submissions(), all.submissions());
    }

    [[nodiscard]] std::size_t partialFrames() const { return m_partialFrames; }

  private:
    struct Truth {
      int object = -1;
      uint32_t viewBits = 0;
      bool needsVisit = false;
      bool viewsFollowOwner = false;
    };

    // Returns what a journal would name, in no order.
    std::vector<uint32_t> change()
    {
      std::vector<uint32_t> changed;

      for (uint32_t i = 0; i < m_truths.size(); ++i)
      {
        auto& truth = m_truths[i];

        if (m_random() % 10 == 0)
        {
          truth = { static_cast<int>(m_random() % 17) - 1, static_cast<uint32_t>(m_random()), m_random() % 5 == 0,
                    m_random() % 8 == 0 };
          changed.insert(changed.begin(), i);
        }
        else if (truth.viewsFollowOwner && m_random() % 4 == 0)
        {
          // A new owner is named by nothing, and only moves the views.
          truth.viewBits = static_cast<uint32_t>(m_random());
        }
      }

      return changed;
    }

    void gather()
    {
      const auto indices = m_redo.indices();
      ASSERT_TRUE(std::ranges::is_sorted(indices));
      ASSERT_EQ(std::ranges::adjacent_find(indices), indices.end());

      m_entries.resize(m_truths.size());

      for (const auto index : indices)
      {
        m_entries[index] = prepare(m_truths[index]);
      }

      const auto visit = [this, indices](const std::size_t index) {
        EXPECT_TRUE(std::ranges::binary_search(indices, static_cast<uint32_t>(index)));
        return visitResult(index);
      };

      if (m_redo.isAll())
      {
        m_kept.gatherAll(std::span{ m_entries }, visit);
      }
      else
      {
        m_kept.gather(std::span{ m_entries }, indices, visit);
      }

      m_redo.settle(std::span{ std::as_const(m_entries) });
    }

    [[nodiscard]] Entry prepare(const Truth& truth)
    {
      Entry entry;
      entry.views = vke::ViewMask::fromBits(truth.viewBits);
      entry.needsVisit = truth.needsVisit;
      entry.viewsFollowOwner = truth.viewsFollowOwner;
      entry.object = truth.needsVisit ? nullptr : objectOf(truth);

      return entry;
    }

    [[nodiscard]] FakeRenderObject* objectOf(const Truth& truth)
    {
      return truth.object < 0 ? nullptr : &m_objects[truth.object];
    }

    [[nodiscard]] FakeRenderObject* visitResult(const std::size_t index) { return objectOf(m_truths[index]); }

    std::mt19937 m_random{ 1234 };
    std::vector<FakeRenderObject> m_objects = std::vector<FakeRenderObject>(16);
    std::vector<Truth> m_truths = std::vector<Truth>(50);
    std::vector<Entry> m_entries;
    Batch m_kept;
    EntryRedoList m_redo;
    std::size_t m_partialFrames = 0;
  };
}

TEST(SubmissionBatchTest, KeptBatchesMatchAFreshGatherOfEveryEntry)
{
  ChangingScene scene;

  for (int frame = 0; frame < 500; ++frame)
  {
    SCOPED_TRACE(frame);
    scene.frame(frame == 0);
    scene.expectMatchesAFreshGather();
  }

  EXPECT_GT(scene.partialFrames(), 400u);
}
