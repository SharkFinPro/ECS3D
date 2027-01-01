#include <gtest/gtest.h>

#include "AssetBroadcast.h"
#include "LogEntry.h"
#include "ProjectAssetChecker.h"
#include "ProjectChecksum.h"
#include "ProjectPacker.h"
#include "ProjectReferenceChecker.h"
#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <string>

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

  AssetRecord skeletonOfModel(const uuids::uuid& model)
  {
    return makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value());
  }

  uuids::uuid knightRig()
  {
    return skeletonOfModel(knight()).uuid;
  }

  // Two models; only the knight has a skeleton of its own.
  void addModels(AssetRegistry& registry)
  {
    registry.registerAsset({ .uuid = knight(), .type = AssetType::Model, .path = "models/knight.glb" });
    registry.registerAsset({ .uuid = squire(), .type = AssetType::Model, .path = "models/squire.glb" });
    registry.registerAsset(skeletonOfModel(knight()));
  }

  uuids::uuid skeletonFieldOf(const AssetRegistry& registry, const uuids::uuid& model)
  {
    return registry.getByUUID(model)->skeleton;
  }

  json setOp(const uuids::uuid& model, const uuids::uuid& skeleton)
  {
    return replication::buildSetModelSkeleton(model, skeleton);
  }

  // A scene, a history and the server's apply of what undo and redo send.
  struct Editing {
    AssetScene scene;
    SceneManager scenes;
    edits::EditHistory history;

    Editing()
    {
      addModels(scene.assetRegistry);
    }

    void set(const uuids::uuid& model, const uuids::uuid& skeleton)
    {
      const auto command = edits::commandForSetModelSkeleton(setOp(model, skeleton), scene.assetRegistry);
      ASSERT_TRUE(command.has_value());
      ASSERT_TRUE(replication::applySetModelSkeleton(scene.assetRegistry, setOp(model, skeleton)));
      history.record(*command);
    }

    void remove(const uuids::uuid& asset)
    {
      const auto op = replication::buildRemoveAsset(asset);
      const auto command = edits::commandForRemoveAsset(op, scene.assetRegistry, scenes);
      ASSERT_TRUE(command.has_value());
      ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, scenes, op));
      history.record(*command);
    }

    edits::HistoryResult step(const bool undo)
    {
      const auto outcome = undo ? history.undo(*scene.objectManager, &scene.assetRegistry)
                                : history.redo(*scene.objectManager, &scene.assetRegistry);
      if (!outcome.messagePayload)
      {
        return outcome.result;
      }

      apply(*outcome.messagePayload);

      return outcome.result;
    }

    void apply(const net::Message& message)
    {
      auto& assets = scene.assetRegistry;
      switch (message.getType())
      {
        case net::MessageType::setModelSkeleton:
          EXPECT_TRUE(replication::applySetModelSkeleton(assets, replication::unpackSetModelSkeleton(message)));
          break;
        case net::MessageType::removeAsset:
          EXPECT_TRUE(replication::applyRemoveAsset(assets, scenes, replication::unpackRemoveAsset(message)));
          break;
        default:
          EXPECT_TRUE(replication::applyAddAsset(assets, scenes, scene.componentRegistry,
                                                 replication::unpackAddAsset(message)));
      }
    }
  };
}

TEST(ModelSkeleton, AProjectKeepsItAndLeavesItOutWhenNil)
{
  AssetRegistry registry;
  addModels(registry);
  ASSERT_TRUE(registry.setModelSkeleton(squire(), knightRig()));

  const json saved = registry.serialize();
  for (const auto& model : saved.at("models"))
  {
    EXPECT_EQ(model.contains("skeleton"), model.at("uuid") == uuidString(squire()));
  }

  AssetRegistry loaded;
  loaded.loadFromJSON(saved);
  EXPECT_EQ(skeletonFieldOf(loaded, squire()), knightRig());
  EXPECT_TRUE(skeletonFieldOf(loaded, knight()).is_nil());
}

TEST(ModelSkeleton, TextThatIsNoUuidReadsAsNil)
{
  for (const json& value : { json("walk"), json(""), json(7), json(nullptr) })
  {
    SCOPED_TRACE(value.dump());
    AssetRegistry registry;
    registry.loadFromJSON({ { "models", json::array({ { { "filePath", "a.glb" }, { "uuid", uuidString(knight()) },
                                                        { "skeleton", value } } }) } });

    ASSERT_NE(registry.getByUUID(knight()), nullptr);
    EXPECT_TRUE(skeletonFieldOf(registry, knight()).is_nil());
  }
}

TEST(ModelSkeleton, ModelsMayShareOneAndAMissingOneIsNotReplaced)
{
  AssetRegistry registry;
  addModels(registry);
  EXPECT_EQ(skeletonForModel(registry, knight()), knightRig());
  EXPECT_FALSE(skeletonForModel(registry, squire()).has_value());

  ASSERT_TRUE(registry.setModelSkeleton(squire(), knightRig()));
  EXPECT_EQ(skeletonForModel(registry, squire()), knightRig());
  EXPECT_EQ(skeletonForModel(registry, knight()), knightRig());

  // The knight has a derived skeleton, which a named one that is missing does not fall back to.
  ASSERT_TRUE(registry.setModelSkeleton(knight(), anotherUUID()));
  EXPECT_FALSE(skeletonForModel(registry, knight()).has_value());
  ASSERT_TRUE(registry.setModelSkeleton(knight(), {}));
  EXPECT_EQ(skeletonForModel(registry, knight()), knightRig());
}

TEST(ModelSkeleton, OnlyAChangeOfAModelCounts)
{
  AssetRegistry registry;
  addModels(registry);
  const auto version = registry.getVersion();

  EXPECT_FALSE(registry.setModelSkeleton(anotherUUID(), knightRig()));
  EXPECT_FALSE(registry.setModelSkeleton(knightRig(), knightRig()));
  EXPECT_FALSE(registry.setModelSkeleton(squire(), {}));
  EXPECT_EQ(registry.getVersion(), version);
  EXPECT_TRUE(registry.setModelSkeleton(squire(), knightRig()));
  EXPECT_NE(registry.getVersion(), version);
}

TEST(ModelSkeleton, ApplyRefusesWhatIsNotAModelAndASkeleton)
{
  AssetRegistry registry;
  addModels(registry);

  EXPECT_FALSE(replication::applySetModelSkeleton(registry, setOp(anotherUUID(), knightRig())));
  EXPECT_FALSE(replication::applySetModelSkeleton(registry, setOp(knightRig(), knightRig())));
  EXPECT_FALSE(replication::applySetModelSkeleton(registry, setOp(squire(), anotherUUID())));
  EXPECT_FALSE(replication::applySetModelSkeleton(registry, setOp(squire(), knight())));
  EXPECT_FALSE(replication::applySetModelSkeleton(registry, { { "uuid", uuidString(squire()) },
                                                              { "skeleton", "walk" } }));
  EXPECT_TRUE(skeletonFieldOf(registry, squire()).is_nil());

  EXPECT_TRUE(replication::applySetModelSkeleton(registry, setOp(squire(), knightRig())));
  EXPECT_EQ(skeletonFieldOf(registry, squire()), knightRig());
  EXPECT_TRUE(replication::applySetModelSkeleton(registry, setOp(squire(), {})));
  EXPECT_TRUE(skeletonFieldOf(registry, squire()).is_nil());
}

TEST(ModelSkeleton, ASnapshotAndAnAddCarryIt)
{
  Editing editing;
  SceneManager viewScenes;
  AssetRegistry view;

  ASSERT_TRUE(editing.scene.assetRegistry.setModelSkeleton(squire(), knightRig()));
  net::Message snapshot(net::MessageType::snapshot);
  ProjectPacker(&editing.scene.assetRegistry, &editing.scenes, editing.scene.componentRegistry, nullptr)
    .pack(snapshot);
  ProjectPacker(&view, &viewScenes, editing.scene.componentRegistry, nullptr).unpack(snapshot);
  EXPECT_EQ(skeletonFieldOf(view, squire()), knightRig());
  EXPECT_TRUE(skeletonFieldOf(view, knight()).is_nil());

  const json blob = { { "assetType", "model" }, { "uuid", uuidString(anotherUUID()) }, { "path", "models/page.glb" },
                      { "skeleton", uuidString(knightRig()) } };
  const auto wired = replication::unpackAddAsset(replication::packAddAsset(blob));
  ASSERT_TRUE(replication::applyAddAsset(view, viewScenes, editing.scene.componentRegistry, wired));
  EXPECT_EQ(skeletonFieldOf(view, anotherUUID()), knightRig());

  const auto added = edits::commandForAddAsset(blob, editing.scene.assetRegistry);
  ASSERT_TRUE(added.has_value());
  editing.history.record(*added);
  ASSERT_TRUE(replication::applyAddAsset(editing.scene.assetRegistry, editing.scenes,
                                         editing.scene.componentRegistry, blob));
  EXPECT_EQ(editing.step(true), edits::HistoryResult::applied);
  ASSERT_EQ(editing.scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(editing.step(false), edits::HistoryResult::applied);
  EXPECT_EQ(skeletonFieldOf(editing.scene.assetRegistry, anotherUUID()), knightRig());
}

TEST(ModelSkeleton, BroadcastsReachAView)
{
  AssetScene scene;
  SceneManager scenes;
  AssetRegistry server;
  AssetRegistry view;
  addModels(server);
  addModels(view);

  const auto receive = [&](const std::optional<net::Message>& message) {
    ASSERT_TRUE(message.has_value());
    EXPECT_TRUE(replication::applyAssetBroadcast(view, scenes, scene.componentRegistry, *message,
                                                 LogCategory::client));
  };

  const auto op = setOp(squire(), knightRig());
  ASSERT_TRUE(replication::applySetModelSkeleton(server, op));
  receive(replication::setModelSkeletonBroadcast(server, op));
  EXPECT_EQ(skeletonFieldOf(view, squire()), knightRig());

  // An add's broadcast replaces a record that differs only in its skeleton.
  ASSERT_TRUE(view.setModelSkeleton(squire(), {}));
  receive(replication::addAssetBroadcast(server, scenes, { { "assetType", "model" }, { "path", "models/squire.glb" },
                                                          { "uuid", uuidString(squire()) } }));
  EXPECT_EQ(skeletonFieldOf(view, squire()), knightRig());

  EXPECT_FALSE(replication::setModelSkeletonBroadcast(server, setOp(anotherUUID(), knightRig())).has_value());
}

TEST(ModelSkeleton, ItIsPartOfTheProjectChecksum)
{
  AssetRegistry registry;
  const SceneManager scenes;
  addModels(registry);
  const auto before = projectChecksum(registry, scenes, ChecksumScope::structure);

  ASSERT_TRUE(registry.setModelSkeleton(squire(), knightRig()));
  EXPECT_NE(projectChecksum(registry, scenes, ChecksumScope::structure), before);
}

TEST(ModelSkeleton, SettingItUndoesAndRedoes)
{
  Editing editing;
  editing.set(squire(), knightRig());
  EXPECT_EQ(editing.history.nextUndoIsReversible(), true);

  EXPECT_EQ(editing.step(true), edits::HistoryResult::applied);
  EXPECT_TRUE(skeletonFieldOf(editing.scene.assetRegistry, squire()).is_nil());
  EXPECT_EQ(editing.step(false), edits::HistoryResult::applied);
  EXPECT_EQ(skeletonFieldOf(editing.scene.assetRegistry, squire()), knightRig());
}

TEST(ModelSkeleton, UndoRefusesAChangedValueAndASkeletonThatIsGone)
{
  Editing changed;
  changed.set(squire(), knightRig());
  ASSERT_TRUE(changed.scene.assetRegistry.setModelSkeleton(squire(), {}));
  EXPECT_EQ(changed.step(true), edits::HistoryResult::targetChanged);

  Editing gone;
  gone.set(squire(), knightRig());
  gone.set(squire(), {});
  gone.scene.assetRegistry.removeAsset(knightRig());
  const auto outcome = gone.history.undo(*gone.scene.objectManager, &gone.scene.assetRegistry);
  EXPECT_EQ(outcome.result, edits::HistoryResult::targetMissing);
  EXPECT_EQ(outcome.conflict, knightRig());
}

TEST(ModelSkeleton, UndoingARemovedModelBringsItsSkeletonBack)
{
  Editing editing;
  ASSERT_TRUE(editing.scene.assetRegistry.setModelSkeleton(squire(), knightRig()));
  editing.remove(squire());

  EXPECT_EQ(editing.step(true), edits::HistoryResult::applied);
  ASSERT_NE(editing.scene.assetRegistry.getByUUID(squire()), nullptr);
  EXPECT_EQ(skeletonFieldOf(editing.scene.assetRegistry, squire()), knightRig());

  // A redo of the removal is refused once the record is another one.
  ASSERT_TRUE(editing.scene.assetRegistry.setModelSkeleton(squire(), {}));
  EXPECT_EQ(editing.step(false), edits::HistoryResult::targetChanged);
}

TEST(ModelSkeleton, TheCommandNamesTheModelAndBothSkeletons)
{
  AssetScene scene;
  addModels(scene.assetRegistry);
  const auto command = edits::EditCommand::setModelSkeleton(squire(), knightRig(), anotherUUID());

  EXPECT_EQ(command.describeForMenu(*scene.objectManager, &scene.assetRegistry), "Set Skeleton of squire.glb");
  EXPECT_EQ(command.describeForMenu(*scene.objectManager, nullptr), "Set Skeleton of Model");

  const auto targets = command.targets();
  ASSERT_EQ(targets.size(), 3u);
  EXPECT_EQ(targets[0].uuid, squire());
  EXPECT_EQ(targets[1].uuid, knightRig());
  EXPECT_EQ(targets[2].uuid, anotherUUID());
  EXPECT_FALSE(edits::targetsOverlap(targets[0], edits::EditCommand::renameAsset(squire(), "", "A").targets()[0]));
  EXPECT_TRUE(edits::targetsOverlap(targets[1], edits::EditCommand::removeAsset(
    knightRig(), AssetType::Skeleton, "rig", "", "", "").targets()[0]));

  EXPECT_FALSE(edits::commandForSetModelSkeleton(setOp(knightRig(), {}), scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForSetModelSkeleton({ { "uuid", uuidString(squire()) } },
                                                 scene.assetRegistry).has_value());
}

TEST(ModelSkeleton, TheProjectCheckerReportsABadOrMissingOne)
{
  const fixtures::Scene scene;
  const auto check = [&](const json& skeleton) {
    const json assets = { { "models", json::array({ { { "name", "a.glb" }, { "filePath", "a.glb" },
                                                      { "uuid", uuidString(knight()) },
                                                      { "skeleton", skeleton } } }) } };
    ProjectProblems problems = ProjectAssetChecker(scene.componentRegistry, false).check(assets);
    checkProjectReferences({ { "assets", assets } }, problems);

    return problems;
  };

  EXPECT_TRUE(check(uuidString(uuids::uuid{})).empty());

  const auto missing = check(uuidString(anotherUUID()));
  ASSERT_EQ(missing.size(), 1u);
  EXPECT_EQ(missing.front().path, "assets.models[0].skeleton");
  EXPECT_EQ(missing.front().message, "no skeleton has this uuid");
  EXPECT_TRUE(missing.front().warning);

  const auto malformed = check("walk");
  ASSERT_EQ(malformed.size(), 1u);
  EXPECT_EQ(malformed.front().message, "not a uuid: \"walk\"");
  EXPECT_FALSE(malformed.front().warning);

  const auto number = check(7);
  ASSERT_EQ(number.size(), 1u);
  EXPECT_FALSE(number.front().warning);
}
