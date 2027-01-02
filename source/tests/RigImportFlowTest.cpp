#include <gtest/gtest.h>

#include "RecordEditsFixtures.h"
#include "RigImportFlow.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"
#include "edits/EditHistory.h"
#include "edits/RigEdits.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace recordEditsFixtures;

  constexpr const char* knightPath = "assets/models/knight.glb";

  Skeleton bones(const std::string& name = "hip")
  {
    return Skeleton::create({ Bone{ .name = name } }).value();
  }

  AnimationClip clip(const std::string& name)
  {
    const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };

    return { .name = name, .duration = 1.0f, .tracks = { track } };
  }

  RigRead rigged(const std::string& bone = "hip")
  {
    return { ImportedRig{ .skeleton = bones(bone), .clips = { clip("walk") }, .warnings = {} }, true };
  }

  uuids::uuid addModel(AssetRegistry& registry, const std::string& path = knightPath,
                       const uuids::uuid& skeleton = {})
  {
    const auto uuid = newUuid();
    registry.registerAsset({ .uuid = uuid, .type = AssetType::Model, .path = path, .skeleton = skeleton });

    return uuid;
  }

  // A skeleton of some other model, which the knight can name.
  uuids::uuid addSkeleton(AssetRegistry& registry, const std::string& bone)
  {
    const auto record = makeSkeletonRecord(addModel(registry, "assets/models/squire.glb"), bones(bone));
    registry.registerAsset(record);

    return record.uuid;
  }

  std::size_t countOf(const edits::RigPlan& plan, const edits::AssetOp::Kind kind)
  {
    return static_cast<std::size_t>(std::ranges::count(plan.ops, kind, &edits::AssetOp::kind));
  }

  class RigImportFlowTest : public testing::Test {
  protected:
    AssetScene m_scene;
    SceneManager m_scenes;
    edits::EditHistory m_history;
    std::vector<std::function<void()>> m_jobs;
    std::vector<bool> m_always;
    // What the next reads give; a read with none throws.
    std::optional<RigRead> m_read = rigged();
    bool m_numberReads = false;
    std::unique_ptr<RigImportFlow> m_flow = std::make_unique<RigImportFlow>(RigImportFlow::Actions{
      .read = [this](const std::filesystem::path&, const bool always) {
        m_always.push_back(always);
        if (!m_read)
        {
          throw std::runtime_error("the file is broken");
        }
        auto read = *m_read;
        // Numbers the reads, so that a test can tell which one was published.
        if (m_numberReads)
        {
          read.rig->warnings = { "read " + std::to_string(m_always.size()) };
        }
        return read;
      },
      .submit = [this](std::function<void()> job) { m_jobs.push_back(std::move(job)); }
    });

    AssetRegistry& assets()
    {
      return m_scene.assetRegistry;
    }

    void request(const std::string& path = knightPath)
    {
      m_flow->request(assets(), path, path);
    }

    void runJobs()
    {
      for (const auto& job : std::exchange(m_jobs, {}))
      {
        job();
      }
    }

    std::optional<RigImportFlow::Result> poll(const bool editable = true)
    {
      return m_flow->poll(assets(), editable);
    }

    // Reads the file and applies the plan as the editor does.
    edits::RigPlan import()
    {
      request();
      runJobs();
      const auto result = poll();
      if (!result)
      {
        ADD_FAILURE() << "nothing was published";
        return {};
      }

      auto applied = edits::applyAssetOps(assets(), m_scenes, m_scene.componentRegistry, result->plan.ops);
      EXPECT_EQ(applied.messages.size(), result->plan.ops.size());
      m_history.recordBatch(std::move(applied.commands));

      return result->plan;
    }

    const AssetRecord& knight()
    {
      return *assets().getByPath(knightPath);
    }
  };
}

TEST_F(RigImportFlowTest, OnlyGltfFilesAreRead)
{
  EXPECT_TRUE(RigImportFlow::reads("a/knight.glb"));
  EXPECT_TRUE(RigImportFlow::reads("knight.GLB"));
  EXPECT_TRUE(RigImportFlow::reads("knight.GlTf"));
  EXPECT_FALSE(RigImportFlow::reads("knight.obj"));
  EXPECT_FALSE(RigImportFlow::reads("knight.fbx"));
  EXPECT_FALSE(RigImportFlow::reads("glb"));
}

TEST_F(RigImportFlowTest, TheModelWaitsForTheReadAndTheWholeImportIsOneUndoStep)
{
  request();
  EXPECT_FALSE(poll().has_value());
  EXPECT_TRUE(assets().getAssets().empty());
  runJobs();
  const auto result = poll();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(poll().has_value());
  EXPECT_TRUE(result->plan.warnings.empty());

  auto applied = edits::applyAssetOps(assets(), m_scenes, m_scene.componentRegistry, result->plan.ops);
  m_history.recordBatch(std::move(applied.commands));
  EXPECT_EQ(assets().getAssets().size(), 3u);
  EXPECT_TRUE(skeletonForModel(assets(), knight().uuid).has_value());
  EXPECT_EQ(m_history.undoDepth(), 1u);
  ASSERT_EQ(m_history.undo(*m_scene.objectManager, &assets()).result, edits::HistoryResult::applied);
  EXPECT_EQ(m_history.undoDepth(), 0u);
}

TEST_F(RigImportFlowTest, AStaticModelOnlyGetsItsRecord)
{
  m_read = RigRead{};
  const auto first = import();

  ASSERT_EQ(first.ops.size(), 1u);
  EXPECT_EQ(first.ops.front().op.at("path"), knightPath);
  EXPECT_FALSE(first.ops.front().op.contains("skeleton"));
  EXPECT_TRUE(first.warnings.empty());

  const auto again = import();
  EXPECT_TRUE(again.ops.empty());
  EXPECT_TRUE(again.warnings.empty());
}

TEST_F(RigImportFlowTest, AReimportFindsTheRecordWhenItFinishes)
{
  request();
  const auto uuid = addModel(assets());
  runJobs();
  const auto result = poll();

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(countOf(result->plan, edits::AssetOp::Kind::add), 2u);   // skeleton and clip, not the model
  static_cast<void>(edits::applyAssetOps(assets(), m_scenes, m_scene.componentRegistry, result->plan.ops));
  EXPECT_EQ(knight().uuid, uuid);
  EXPECT_EQ(assets().getAssets().size(), 3u);
}

TEST_F(RigImportFlowTest, AModelThatIsRiggedIsAlwaysReadAsARig)
{
  import();
  import();
  assets().clear();
  addModel(assets(), knightPath, newUuid());   // names a skeleton the project lost
  request();
  runJobs();

  EXPECT_EQ(m_always, (std::vector<bool>{ false, true, true }));
}

TEST_F(RigImportFlowTest, ASharedSkeletonIsKeptWhileTheBonesFit)
{
  const auto shared = addSkeleton(assets(), "hip");
  addModel(assets(), knightPath, shared);
  const auto plan = import();

  EXPECT_EQ(knight().skeleton, shared);
  EXPECT_EQ(countOf(plan, edits::AssetOp::Kind::setSkeleton), 0u);
  EXPECT_TRUE(plan.warnings.empty());

  m_read = rigged("tail");
  const auto changed = import();

  EXPECT_TRUE(knight().skeleton.is_nil());
  EXPECT_NE(skeletonForModel(assets(), knight().uuid), std::optional(shared));
  EXPECT_NE(assets().skeleton(shared), nullptr);
  ASSERT_FALSE(changed.warnings.empty());
  EXPECT_EQ(changed.warnings.back(),
            "Model 'knight.glb': Its bones no longer fit the shared skeleton, so it has its own now.");
}

TEST_F(RigImportFlowTest, AFailedReadStillAddsTheModel)
{
  m_read.reset();
  const auto plan = import();

  EXPECT_EQ(assets().getAssets().size(), 1u);
  ASSERT_EQ(plan.warnings.size(), 1u);
  EXPECT_EQ(plan.warnings.front(), "Model 'knight.glb': Its skeleton and clips could not be read: the file is broken");

  const auto again = import();
  EXPECT_TRUE(again.ops.empty());
  EXPECT_EQ(again.warnings.size(), 1u);
}

TEST_F(RigImportFlowTest, ARigThatCannotBePlannedStillAddsTheModel)
{
  m_read = rigged("\xff");
  const auto plan = import();

  EXPECT_EQ(assets().getAssets().size(), 1u);
  EXPECT_EQ(knight().type, AssetType::Model);
  ASSERT_FALSE(plan.warnings.empty());
  EXPECT_EQ(plan.warnings.front(), "Model 'knight.glb': The skeleton was not imported: a bone name is not UTF-8.");
}

TEST_F(RigImportFlowTest, AFileWithoutAMeshImportsNoRig)
{
  m_read->hasMeshes = false;
  const auto plan = import();

  EXPECT_EQ(assets().getAssets().size(), 1u);
  ASSERT_EQ(plan.warnings.size(), 1u);
  EXPECT_NE(plan.warnings.front().find("holds no mesh"), std::string::npos);
}

TEST_F(RigImportFlowTest, TheReadersWarningsNameTheModel)
{
  m_read->rig->warnings = { "a bone is renamed" };
  const auto plan = import();

  ASSERT_EQ(plan.warnings.size(), 1u);
  EXPECT_EQ(plan.warnings.front(), "Model 'knight.glb': a bone is renamed");
}

TEST_F(RigImportFlowTest, OnlyTheNewestImportOfAPathIsPublished)
{
  m_numberReads = true;
  request();
  request();
  runJobs();
  const auto result = poll();

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->plan.warnings, std::vector<std::string>{ "Model 'knight.glb': read 2" });
  EXPECT_FALSE(poll().has_value());
}

TEST_F(RigImportFlowTest, ACanceledReadIsNeverPublished)
{
  request();
  m_flow->cancel();
  runJobs();

  EXPECT_FALSE(poll().has_value());
  EXPECT_TRUE(m_always.empty());
  request();
  runJobs();
  EXPECT_TRUE(poll().has_value());
}

TEST_F(RigImportFlowTest, AServerThatStoppedBeingEditableDropsTheResult)
{
  request();
  runJobs();
  const auto result = poll(false);

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->plan.ops.empty());
  ASSERT_EQ(result->plan.warnings.size(), 1u);
  EXPECT_EQ(result->plan.warnings.front(), "Model 'knight.glb': Not added: the server is no longer editable.");
  EXPECT_FALSE(poll().has_value());
}

TEST_F(RigImportFlowTest, AJobMayRunAfterTheFlowIsGone)
{
  request();
  m_flow.reset();
  runJobs();

  EXPECT_TRUE(m_always.empty());
}

TEST_F(RigImportFlowTest, AModelRemovedWhileItsReimportIsReadIsNotAddedAgain)
{
  for (const auto& read : { rigged(), RigRead{} })
  {
    assets().clear();
    m_read = read;
    const auto uuid = addModel(assets());
    request();
    assets().removeAsset(uuid);
    runJobs();
    const auto result = poll();

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->plan.ops.empty());
    EXPECT_EQ(result->plan.warnings, std::vector<std::string>{
      "Model 'knight.glb': It was removed while its file was read, so nothing was imported." });
  }
}

TEST_F(RigImportFlowTest, AModelImportedAgainAfterItsRemovalIsAdded)
{
  const auto uuid = addModel(assets());
  request();
  assets().removeAsset(uuid);
  request();
  runJobs();
  const auto result = poll();

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(countOf(result->plan, edits::AssetOp::Kind::add), 3u);   // model, skeleton and clip
}

TEST_F(RigImportFlowTest, ANewModelImportedTwiceBeforeItsReadIsAdded)
{
  request();
  import();

  EXPECT_NE(assets().getByPath(knightPath), nullptr);
}

TEST_F(RigImportFlowTest, AnImportIsPendingUntilItEndsOneWayOrAnother)
{
  EXPECT_FALSE(m_flow->hasPending());
  const auto endsAfterPoll = [this](const bool editable) {
    EXPECT_TRUE(m_flow->hasPending());
    runJobs();
    EXPECT_TRUE(m_flow->hasPending());
    static_cast<void>(poll(editable));
    EXPECT_FALSE(m_flow->hasPending());
  };

  m_read = RigRead{};
  request();
  endsAfterPoll(true);

  addModel(assets());
  request();   // nothing to change
  endsAfterPoll(true);

  m_read.reset();
  request();   // fails
  endsAfterPoll(true);

  m_read = rigged();
  request();
  request();   // replaces the first
  endsAfterPoll(true);

  request();
  endsAfterPoll(false);

  request();
  assets().clear();   // removed meanwhile
  endsAfterPoll(true);

  request();
  m_flow->cancel();
  EXPECT_FALSE(m_flow->hasPending());
}
