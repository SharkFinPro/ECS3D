#include <gtest/gtest.h>

#include "ProjectAssetChecker.h"
#include "ProjectPacker.h"
#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "animation/AnimationCodec.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRecordValidation.h"
#include "assets/AssetRegistry.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "edits/RigEdits.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace {
  using json = nlohmann::json;
  using namespace recordEditsFixtures;

  uuids::uuid knight()
  {
    return uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  }

  uuids::uuid squire()
  {
    return uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();
  }

  Skeleton bones(const std::string& name = "hip")
  {
    return Skeleton::create({ Bone{ .name = name } }).value();
  }

  AnimationClip clip(const std::string& name, const float duration = 1.0f)
  {
    const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };

    return { .name = name, .duration = duration, .tracks = { track } };
  }

  edits::RigModel knightModel()
  {
    return { .uuid = knight(), .path = "models/knight.glb", .label = "knight" };
  }

  uuids::uuid knightRig()
  {
    return makeSkeletonRecord(knight(), bones()).uuid;
  }

  uuids::uuid knightClip(const std::string& name)
  {
    return makeClipRecord(knight(), clip(name)).uuid;
  }

  // The registry as a project holds it, in an order that does not depend on the map.
  json sorted(const AssetRegistry& registry)
  {
    json held = registry.serialize();
    for (auto& [key, list] : held.items())
    {
      std::sort(list.begin(), list.end(), [](const json& a, const json& b) { return a.dump() < b.dump(); });
    }

    return held;
  }

  // The editor's registry and history, beside a server that only sees the messages.
  struct Editing {
    AssetScene scene;
    AssetRegistry server;
    SceneManager scenes;
    SceneManager serverScenes;
    edits::EditHistory history;

    AssetRegistry& assets()
    {
      return scene.assetRegistry;
    }

    void receive(AssetRegistry& registry, SceneManager& manager, const net::Message& message)
    {
      switch (message.getType())
      {
        case net::MessageType::addAsset:
          EXPECT_TRUE(replication::applyAddAsset(registry, manager, scene.componentRegistry,
                                                 replication::unpackAddAsset(message)));
          break;
        case net::MessageType::removeAsset:
          EXPECT_TRUE(replication::applyRemoveAsset(registry, manager, replication::unpackRemoveAsset(message)));
          break;
        default:
          EXPECT_TRUE(replication::applySetModelSkeleton(registry, replication::unpackSetModelSkeleton(message)));
      }
    }

    edits::AppliedAssetOps run(const edits::RigPlan& plan)
    {
      auto applied = edits::applyAssetOps(assets(), scenes, scene.componentRegistry, plan.ops);
      EXPECT_EQ(applied.messages.size(), plan.ops.size());
      EXPECT_TRUE(applied.recordable);
      for (const auto& message : applied.messages)
      {
        receive(server, serverScenes, message);
      }

      history.recordBatch(applied.commands);
      EXPECT_EQ(sorted(server), sorted(assets()));

      return applied;
    }

    void import(const std::vector<AnimationClip>& clips, const Skeleton& skeleton = bones())
    {
      run(edits::planRigImport(assets(), knightModel(), skeleton, clips));
    }

    void step(const bool undo)
    {
      const auto outcome = undo ? history.undo(*scene.objectManager, &assets())
                                : history.redo(*scene.objectManager, &assets());
      ASSERT_EQ(outcome.result, edits::HistoryResult::applied);

      auto messages = outcome.messagePayloads;
      if (outcome.messagePayload)
      {
        messages.push_back(*outcome.messagePayload);
      }

      for (const auto& message : messages)
      {
        receive(assets(), scenes, message);
        receive(server, serverScenes, message);
      }

      EXPECT_EQ(sorted(server), sorted(assets()));
    }

    std::string undoLabel()
    {
      return history.nextUndoLabel(*scene.objectManager, &assets()).value_or("");
    }
  };

  std::size_t countOf(const edits::RigPlan& plan, const edits::AssetOp::Kind kind)
  {
    return static_cast<std::size_t>(std::ranges::count(plan.ops, kind, &edits::AssetOp::kind));
  }
}

TEST(RigEdits, AFreshImportIsOneUndoStepThatRedoBringsBack)
{
  Editing editing;
  const auto empty = sorted(editing.assets());
  editing.import({ clip("walk"), clip("idle") });

  ASSERT_NE(editing.assets().getByUUID(knightRig()), nullptr);
  EXPECT_EQ(editing.assets().getByUUID(knightRig())->displayName, "knight skeleton");
  EXPECT_NE(editing.assets().getByUUID(knightClip("walk")), nullptr);
  EXPECT_NE(editing.assets().getByUUID(knight()), nullptr);
  EXPECT_EQ(skeletonForModel(editing.assets(), knight()), knightRig());
  EXPECT_EQ(editing.history.undoDepth(), 1u);
  EXPECT_EQ(editing.undoLabel(), "Add Asset knight.glb");

  const auto imported = sorted(editing.assets());
  editing.step(true);
  EXPECT_EQ(sorted(editing.assets()), empty);
  editing.step(false);
  EXPECT_EQ(sorted(editing.assets()), imported);
}

TEST(RigEdits, ASkeletonAddedWithoutItsModelIsNamedByItsDisplayName)
{
  Editing editing;
  const AssetRecord model{ .uuid = knight(), .type = AssetType::Model, .path = "models/knight.glb" };
  editing.assets().registerAsset(model);
  editing.server.registerAsset(model);
  editing.import({ clip("walk") });
  EXPECT_EQ(editing.undoLabel(), "Add Asset knight skeleton");

  editing.step(true);
  EXPECT_EQ(editing.history.nextRedoLabel(*editing.scene.objectManager, &editing.assets()),
            "Add Asset knight skeleton");

  editing.step(false);
  editing.assets().renameAsset(knightRig(), "Body");
  EXPECT_EQ(editing.undoLabel(), "Add Asset Body");
}

TEST(RigEdits, TheSameFileTwiceChangesNothing)
{
  Editing editing;
  editing.import({ clip("walk") });

  EXPECT_TRUE(edits::planRigImport(editing.assets(), knightModel(), bones(), { clip("walk") }).ops.empty());

  AssetRegistry loaded;
  loaded.loadFromJSON(editing.assets().serialize());
  EXPECT_TRUE(edits::planRigImport(loaded, knightModel(), bones(), { clip("walk") }).ops.empty());
  EXPECT_FALSE(edits::planRigImport(loaded, knightModel(), bones(), { clip("walk", 2.0f) }).ops.empty());
}

TEST(RigEdits, ImportingAgainReplacesAndRemovesAndUndoes)
{
  Editing editing;
  editing.import({ clip("walk"), clip("idle") });
  editing.assets().renameAsset(knightRig(), "Body");
  editing.assets().renameAsset(knightClip("walk"), "Stroll");
  editing.server.renameAsset(knightRig(), "Body");
  editing.server.renameAsset(knightClip("walk"), "Stroll");
  const auto before = sorted(editing.assets());

  editing.import({ clip("walk", 2.0f) }, bones("spine"));

  EXPECT_EQ(editing.assets().getByUUID(knightClip("idle")), nullptr);
  EXPECT_EQ(editing.assets().animationClip(knightClip("walk"))->clip.duration, 2.0f);
  EXPECT_EQ(editing.assets().getByUUID(knightClip("walk"))->displayName, "Stroll");
  EXPECT_EQ(editing.assets().getByUUID(knightRig())->displayName, "Body");
  EXPECT_EQ(editing.assets().skeleton(knightRig())->skeleton.findBone("spine"), 0);
  EXPECT_EQ(editing.undoLabel(), "Replace Asset Skeleton 11111111");

  const auto after = sorted(editing.assets());
  editing.step(true);
  EXPECT_EQ(sorted(editing.assets()), before);
  editing.step(false);
  EXPECT_EQ(sorted(editing.assets()), after);
}

TEST(RigEdits, ImportingAgainKeepsTheEventsOfAClip)
{
  Editing editing;
  auto walk = clip("walk", 2.0f);
  walk.events = { { "left", 0.5f }, { "right", 1.5f } };
  editing.import({ walk });
  const auto before = sorted(editing.assets());

  // A file brings no events: the same samples change nothing.
  EXPECT_TRUE(edits::planRigImport(editing.assets(), knightModel(), bones(), { clip("walk", 2.0f) }).ops.empty());

  editing.import({ clip("walk", 1.0f) });
  const std::vector<ClipEvent> kept = { { "left", 0.5f }, { "right", 1.0f } };
  EXPECT_EQ(editing.assets().animationClip(knightClip("walk"))->clip.events, kept);
  EXPECT_TRUE(edits::planRigImport(editing.assets(), knightModel(), bones(), { clip("walk", 1.0f) }).ops.empty());

  editing.step(true);
  EXPECT_EQ(sorted(editing.assets()), before);
}

TEST(RigEdits, ClipsFromAnotherFileSurviveTheOwnersImport)
{
  Editing editing;
  editing.import({ clip("walk") });
  editing.run(edits::planClipImport(editing.assets(), knightRig(), { clip("wave") }));
  ASSERT_NE(editing.assets().getByUUID(knightClip("wave")), nullptr);
  EXPECT_TRUE(isSeparateClip(*editing.assets().getByUUID(knightClip("wave"))));

  // The owner's file lacks it, so it stays; the clip it does lack is removed.
  editing.import({ clip("run") });
  EXPECT_NE(editing.assets().getByUUID(knightClip("wave")), nullptr);
  EXPECT_EQ(editing.assets().getByUUID(knightClip("walk")), nullptr);

  // Replacing it from another file keeps the mark.
  editing.run(edits::planClipImport(editing.assets(), knightRig(), { clip("wave", 2.0f), clip("run", 2.0f) }));
  EXPECT_TRUE(isSeparateClip(*editing.assets().getByUUID(knightClip("wave"))));
  EXPECT_FALSE(isSeparateClip(*editing.assets().getByUUID(knightClip("run"))));

  // The owner's file having the name takes the clip over.
  editing.import({ clip("run"), clip("wave") });
  EXPECT_FALSE(isSeparateClip(*editing.assets().getByUUID(knightClip("wave"))));
  editing.import({ clip("run") });
  EXPECT_EQ(editing.assets().getByUUID(knightClip("wave")), nullptr);
}

TEST(RigEdits, TheSeparateMarkSurvivesAProjectAndASnapshot)
{
  Editing editing;
  editing.import({ clip("walk") });
  editing.run(edits::planClipImport(editing.assets(), knightRig(), { clip("wave") }));
  const auto wave = knightClip("wave");

  AssetRegistry loaded;
  loaded.loadFromJSON(editing.assets().serialize());
  ASSERT_NE(loaded.getByUUID(wave), nullptr);
  EXPECT_TRUE(isSeparateClip(*loaded.getByUUID(wave)));

  SceneManager viewScenes;
  AssetRegistry view;
  net::Message snapshot(net::MessageType::snapshot);
  ProjectPacker(&editing.assets(), &editing.scenes, editing.scene.componentRegistry, nullptr).pack(snapshot);
  ProjectPacker(&view, &viewScenes, editing.scene.componentRegistry, nullptr).unpack(snapshot);
  ASSERT_NE(view.getByUUID(wave), nullptr);
  EXPECT_TRUE(isSeparateClip(*view.getByUUID(wave)));

  const json project = editing.assets().serialize();
  EXPECT_TRUE(ProjectAssetChecker(editing.scene.componentRegistry, false).check(project).empty());
}

TEST(RigEdits, ASharedSkeletonGetsOnlyTheClipsItLacks)
{
  Editing editing;
  editing.import({ clip("walk") });
  editing.run({ .ops = { { edits::AssetOp::Kind::add,
                           { { "assetType", "model" }, { "uuid", uuidString(squire()) },
                             { "path", "models/squire.glb" } } } } });
  const auto before = sorted(editing.assets());

  const edits::RigModel model{ .uuid = squire(), .path = "models/squire.glb", .label = "squire",
                               .sharedSkeleton = knightRig() };
  const auto plan = edits::planRigImport(editing.assets(), model, bones("other"),
                                         { clip("walk", 3.0f), clip("wave") });
  ASSERT_EQ(plan.ops.size(), 2u);
  EXPECT_EQ(plan.ops.back().kind, edits::AssetOp::Kind::setSkeleton);
  editing.run(plan);

  EXPECT_EQ(editing.assets().getByUUID(squire())->skeleton, knightRig());
  EXPECT_EQ(editing.assets().animationClip(knightClip("walk"))->clip.duration, 1.0f);
  EXPECT_TRUE(isSeparateClip(*editing.assets().getByUUID(knightClip("wave"))));
  EXPECT_FALSE(editing.assets().skeleton(makeSkeletonRecord(squire(), bones()).uuid));
  EXPECT_EQ(editing.undoLabel(), "Set Skeleton of squire.glb");

  const auto after = sorted(editing.assets());
  editing.step(true);
  EXPECT_EQ(sorted(editing.assets()), before);
  EXPECT_TRUE(editing.assets().getByUUID(squire())->skeleton.is_nil());
  editing.step(false);
  EXPECT_EQ(sorted(editing.assets()), after);

  // Back to its own skeleton.
  editing.run(edits::planRigImport(editing.assets(), { .uuid = squire(), .label = "squire" }, bones("spine"), {}));
  EXPECT_TRUE(editing.assets().getByUUID(squire())->skeleton.is_nil());
  EXPECT_TRUE(skeletonForModel(editing.assets(), squire()).has_value());
  editing.step(true);
  EXPECT_EQ(sorted(editing.assets()), after);
}

TEST(RigEdits, ANewModelMayBeAddedWithASharedSkeleton)
{
  Editing editing;
  editing.import({});
  const auto before = sorted(editing.assets());

  const edits::RigModel model{ .uuid = squire(), .path = "models/squire.glb", .label = "squire",
                               .sharedSkeleton = knightRig() };
  editing.run(edits::planRigImport(editing.assets(), model, bones(), { clip("wave") }));
  EXPECT_EQ(editing.assets().getByUUID(squire())->skeleton, knightRig());

  const auto after = sorted(editing.assets());
  editing.step(true);
  EXPECT_EQ(sorted(editing.assets()), before);
  editing.step(false);
  EXPECT_EQ(sorted(editing.assets()), after);
}

TEST(RigEdits, RedoIsRefusedWholeWhenTheSharedSkeletonIsGone)
{
  Editing editing;
  editing.import({});
  const edits::RigModel model{ .uuid = squire(), .path = "models/squire.glb", .label = "squire",
                               .sharedSkeleton = knightRig() };
  editing.run(edits::planRigImport(editing.assets(), model, bones(), { clip("wave") }));
  editing.step(true);
  editing.assets().removeAsset(knightRig());

  const auto outcome = editing.history.redo(*editing.scene.objectManager, &editing.assets());

  EXPECT_EQ(outcome.result, edits::HistoryResult::targetMissing);
  EXPECT_EQ(outcome.conflict, knightRig());
  EXPECT_TRUE(outcome.messagePayloads.empty());
  EXPECT_FALSE(outcome.messagePayload.has_value());
}

TEST(RigEdits, ABoneNameThatIsNotUtf8PlansNothing)
{
  Editing editing;

  const auto plan = edits::planRigImport(editing.assets(), knightModel(), bones("\xff"), { clip("walk") });

  EXPECT_TRUE(plan.ops.empty());
  ASSERT_EQ(plan.warnings.size(), 1u);
  EXPECT_EQ(plan.warnings[0], "The skeleton was not imported: a bone name is not UTF-8.");
}

TEST(RigEdits, ALabelThatIsNotUtf8CanStillBeSaved)
{
  Editing editing;
  auto model = knightModel();
  model.label = "kni\xff";
  editing.run(edits::planRigImport(editing.assets(), model, bones(), {}));

  EXPECT_EQ(editing.assets().getByUUID(knightRig())->displayName, "kni\xef\xbf\xbd skeleton");
  EXPECT_NO_THROW(static_cast<void>(editing.assets().serialize().dump()));
}

TEST(RigEdits, AClipThatTurnsUnsoundKeepsItsOldRecord)
{
  Editing editing;
  editing.import({ clip("walk") });

  const auto plan = edits::planRigImport(editing.assets(), knightModel(), bones(), { clip("walk", -1.0f) });

  EXPECT_TRUE(plan.ops.empty());
  EXPECT_EQ(plan.warnings.size(), 1u);
}

TEST(RigEdits, ATooLargeClipIsSkippedAndTheOldOneStays)
{
  Editing editing;
  editing.import({ clip("walk") });

  constexpr std::size_t intervals = 1'080'000;
  auto huge = clip("walk", static_cast<float>(intervals) / AnimationClip::defaultSampleRate);
  huge.tracks[0].translations.assign(intervals + 1, glm::vec3(1.0f));
  ASSERT_FALSE(clipProblem(huge).has_value());
  ASSERT_GT(makeClipRecord(knight(), huge).body.size(), edits::maxRigBodyBytes);

  const auto plan = edits::planRigImport(editing.assets(), knightModel(), bones(), { huge });
  EXPECT_TRUE(plan.ops.empty());
  ASSERT_EQ(plan.warnings.size(), 1u);
  EXPECT_NE(plan.warnings[0].find("too large"), std::string::npos);
}

TEST(RigEdits, ClipsTheRegistryWouldRefuseAreSkipped)
{
  Editing editing;
  auto unsound = clip("bad", -1.0f);

  const auto plan = edits::planRigImport(editing.assets(), knightModel(), bones(),
                                         { clip("walk"), clip("walk", 2.0f), clip(""), unsound,
                                           clip(std::string(maxAssetNameLength, 'a')), clip("\xff") });

  EXPECT_EQ(plan.warnings.size(), 5u);
  EXPECT_EQ(plan.ops.size(), 3u);
  editing.run(plan);
  EXPECT_EQ(editing.assets().animationClip(knightClip("walk"))->clip.duration, 1.0f);
}

TEST(RigEdits, ASkeletonNameIsCutOnACharacter)
{
  Editing editing;
  auto model = knightModel();
  // The limit falls inside the last two-byte character.
  model.label = std::string(maxAssetNameLength - 1, 'a') + "\xc3\xa9";
  editing.run(edits::planRigImport(editing.assets(), model, bones(), {}));

  EXPECT_EQ(editing.assets().getByUUID(knightRig())->displayName, std::string(maxAssetNameLength - 1, 'a'));
}

TEST(RigEdits, AModelThatCannotBeAddedPlansNothing)
{
  Editing editing;
  editing.import({});

  const edits::RigModel taken{ .uuid = squire(), .path = "models/knight.glb", .label = "squire" };
  const edits::RigModel outside{ .uuid = squire(), .path = "../squire.glb", .label = "squire" };
  const edits::RigModel notAModel{ .uuid = knightRig(), .path = "models/rig.glb", .label = "rig" };
  const edits::RigModel lost{ .uuid = squire(), .path = "models/squire.glb", .label = "squire",
                              .sharedSkeleton = anotherUUID() };
  for (const auto& model : { taken, outside, notAModel, lost })
  {
    const auto plan = edits::planRigImport(editing.assets(), model, bones(), { clip("walk") });
    EXPECT_TRUE(plan.ops.empty());
    EXPECT_EQ(plan.warnings.size(), 1u);
  }

  const auto unknown = edits::planClipImport(editing.assets(), anotherUUID(), { clip("walk") });
  EXPECT_TRUE(unknown.ops.empty());
  EXPECT_EQ(unknown.warnings.size(), 1u);
}

TEST(RigEdits, ChangingASharedSkeletonWarns)
{
  Editing editing;
  editing.import({});
  editing.run(edits::planRigImport(editing.assets(),
                                   { .uuid = squire(), .path = "models/squire.glb", .label = "squire",
                                     .sharedSkeleton = knightRig() }, bones(), {}));

  EXPECT_TRUE(edits::planRigImport(editing.assets(), knightModel(), bones(), {}).warnings.empty());

  const auto plan = edits::planRigImport(editing.assets(), knightModel(), bones("spine"), {});
  EXPECT_EQ(countOf(plan, edits::AssetOp::Kind::add), 1u);
  ASSERT_EQ(plan.warnings.size(), 1u);
  EXPECT_NE(plan.warnings[0].find("1 other model"), std::string::npos);
}

TEST(RigEdits, ARefusedOpStopsTheRest)
{
  Editing editing;
  const auto skeleton = makeSkeletonRecord(knight(), bones());
  const edits::AssetOp add{ edits::AssetOp::Kind::add, { { "assetType", "skeleton" },
    { "uuid", uuidString(skeleton.uuid) }, { "name", skeleton.path }, { "body", skeleton.body } } };
  const edits::AssetOp refused{ edits::AssetOp::Kind::remove, replication::buildRemoveAsset(anotherUUID()) };
  const edits::AssetOp model{ edits::AssetOp::Kind::add, { { "assetType", "model" },
    { "uuid", uuidString(knight()) }, { "path", "models/knight.glb" } } };

  const auto applied = edits::applyAssetOps(editing.assets(), editing.scenes, editing.scene.componentRegistry,
                                            { add, refused, model });

  EXPECT_EQ(applied.messages.size(), 1u);
  EXPECT_EQ(applied.commands.size(), 1u);
  EXPECT_TRUE(applied.recordable);
  EXPECT_EQ(editing.assets().getByUUID(knight()), nullptr);

  // Adding what is already there changes nothing, so it has no reverse.
  const auto again = edits::applyAssetOps(editing.assets(), editing.scenes, editing.scene.componentRegistry,
                                          { model, add });
  EXPECT_EQ(again.messages.size(), 2u);
  EXPECT_FALSE(again.recordable);
  EXPECT_TRUE(again.commands.empty());
}

TEST(RigEdits, DeletingASkeletonKeepsItsLabel)
{
  Editing editing;
  editing.import({ clip("walk") });

  auto removal = edits::assetRemoval(knightRig(), editing.assets(), editing.scenes);
  editing.history.recordBatch(std::move(removal.commands));

  EXPECT_EQ(editing.undoLabel(), "Delete Asset Skeleton 11111111");
}
