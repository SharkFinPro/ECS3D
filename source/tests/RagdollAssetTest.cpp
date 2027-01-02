#include <gtest/gtest.h>

#include "AssetBroadcast.h"
#include "AssetDisplay.h"
#include "AssetRemovalNote.h"
#include "ProjectAssetChecker.h"
#include "ProjectPacker.h"
#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "animation/RagdollCodec.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"
#include "edits/AssetWireType.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "edits/RigEdits.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {
  using json = nlohmann::json;
  using namespace recordEditsFixtures;
  using Uuids = std::vector<uuids::uuid>;

  uuids::uuid knight()
  {
    return uuids::uuid::from_string("6f9619ff-8b86-4d01-b42d-00cf4fc964ff").value();
  }

  uuids::uuid squire()
  {
    return uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();
  }

  Skeleton hipSkeleton(const std::string& bone = "hip")
  {
    return Skeleton::create({ Bone{ .name = bone } }).value();
  }

  AnimationClip clipNamed(const std::string& name)
  {
    const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };

    return { .name = name, .duration = 1.0f, .tracks = { track } };
  }

  RagdollDefinition hipRagdoll(const std::string& bone = "hip", const float mass = 1.0f)
  {
    return { { RagdollBody{ .bone = bone, .mass = mass } } };
  }

  AssetRecord skeletonRecord()
  {
    return makeSkeletonRecord(knight(), hipSkeleton());
  }

  AssetRecord ragdollRecord(const float mass = 1.0f)
  {
    return makeRagdollRecord(knight(), hipRagdoll("hip", mass));
  }

  AssetRecord clipRecord()
  {
    return makeClipRecord(knight(), clipNamed("ragdoll"));
  }

  // The knight has a skeleton, a ragdoll and a clip that is also named "ragdoll".
  void addRig(AssetRegistry& registry)
  {
    registry.registerAsset({ .uuid = knight(), .type = AssetType::Model, .path = "models/knight.glb" });
    registry.registerAsset(skeletonRecord());
    registry.registerAsset(ragdollRecord());
    registry.registerAsset(clipRecord());
  }

  void addSquire(AssetRegistry& registry)
  {
    registry.registerAsset({ .uuid = squire(), .type = AssetType::Model, .path = "models/squire.glb" });
    ASSERT_TRUE(registry.setModelSkeleton(squire(), skeletonRecord().uuid));
  }

  std::map<std::string, std::string> contents(const AssetRegistry& registry)
  {
    std::map<std::string, std::string> held;
    for (const auto& [uuid, record] : registry.getAssets())
    {
      held[uuidString(uuid)] = record.path + "|" + record.body;
    }

    return held;
  }

  bool holdsRagdoll(const AssetRegistry& registry)
  {
    const auto ragdoll = registry.ragdoll(ragdollRecord().uuid);

    return ragdoll && ragdoll->skeleton == skeletonRecord().uuid && ragdoll->ragdoll == hipRagdoll() &&
           ragdollForSkeleton(registry, skeletonRecord().uuid) == ragdollRecord().uuid;
  }

  json addBlob(const AssetRecord& record)
  {
    return { { "assetType", edits::assetTypeToWireString(record.type) }, { "uuid", uuidString(record.uuid) },
             { "name", record.path }, { "body", record.body } };
  }

  std::function<void(AssetRecord&)> inBody(const std::function<void(json&)>& change)
  {
    return [change](AssetRecord& record) {
      auto body = json::parse(record.body);
      change(body);
      record.body = body.dump();
    };
  }

  json checkedList(const AssetRecord& record)
  {
    return json::array({ { { "name", record.path }, { "uuid", uuidString(record.uuid) },
                           { "body", json::parse(record.body) } } });
  }
}

TEST(RagdollAsset, ItIsKeyedByTheModelBesideAClipNamedRagdoll)
{
  AssetRegistry registry;
  addRig(registry);

  EXPECT_EQ(ragdollRecord().uuid, animationAssetId(knight(), "ragdoll"));
  EXPECT_EQ(ragdollRecord().path, uuidString(knight()) + "/ragdoll");
  EXPECT_EQ(clipRecord().path, uuidString(skeletonRecord().uuid) + "/ragdoll");
  EXPECT_TRUE(holdsRagdoll(registry));
  EXPECT_NE(registry.animationClip(clipRecord().uuid), nullptr);
  EXPECT_EQ(clipsForSkeleton(registry, skeletonRecord().uuid), Uuids{ clipRecord().uuid });
  EXPECT_EQ(assetDisplay::name(*registry.getByUUID(ragdollRecord().uuid)), "Ragdoll 6f9619ff");
}

TEST(RagdollAsset, ProjectsAndSnapshotsKeepEveryRagdoll)
{
  constexpr int rigs = 20;
  AssetRegistry registry;
  for (int i = 0; i < rigs; ++i)
  {
    const auto owner = animationAssetId(knight(), std::to_string(i));
    registry.registerAsset(makeSkeletonRecord(owner, hipSkeleton()));
    registry.registerAsset(makeRagdollRecord(owner, hipRagdoll()));
  }
  ASSERT_EQ(registry.getAssets().size(), 2u * rigs);

  const auto saved = registry.serialize();
  ASSERT_EQ(saved.at("ragdolls").size(), static_cast<std::size_t>(rigs));
  AssetRegistry fromFile;
  fromFile.loadFromJSON(saved);
  EXPECT_EQ(contents(fromFile), contents(registry));

  net::Message message(net::MessageType::snapshot);
  registry.pack(message);
  AssetRegistry fromWire;
  net::MessageReader reader(message);
  fromWire.unpack(reader);
  EXPECT_EQ(contents(fromWire), contents(registry));

  const fixtures::Scene scene;
  SceneManager scenes;
  SceneManager viewScenes;
  AssetRegistry view;
  net::Message snapshot(net::MessageType::snapshot);
  ProjectPacker(&registry, &scenes, scene.componentRegistry, nullptr).pack(snapshot);
  ProjectPacker(&view, &viewScenes, scene.componentRegistry, nullptr).unpack(snapshot);
  EXPECT_EQ(contents(view), contents(registry));
}

TEST(RagdollAsset, AnUnusableRecordIsRefusedWithItsReason)
{
  const std::vector<std::pair<const char*, std::function<void(AssetRecord&)>>> cases = {
    { "does not parse", [](AssetRecord& record) { record.body = "nope"; } },
    { "not a version 1 ragdoll", inBody([](json& b) { b["bodies"] = 3; }) },
    { "names no skeleton", inBody([](json& b) { b.erase("skeleton"); }) },
    { "there is no skeleton", inBody([](json& b) { b["skeleton"] = uuidString(someOtherUUID()); }) },
    { "not the one derived", [](AssetRecord& record) { record.uuid = anotherUUID(); } },
    { "not the key", [](AssetRecord& record) { record.path = clipRecord().path; } }
  };

  for (const auto& [reason, breakIt] : cases)
  {
    SCOPED_TRACE(reason);
    AssetRegistry registry;
    registry.registerAsset(skeletonRecord());
    auto bad = ragdollRecord();
    breakIt(bad);

    EXPECT_NE(animationRecordProblem(registry, bad).value_or("").find(reason), std::string::npos);
    registry.registerAsset(bad);
    EXPECT_EQ(registry.getAssets().size(), 1u);

    EXPECT_FALSE(animationRecordProblem(registry, ragdollRecord()).has_value());
    registry.registerAsset(ragdollRecord());
    EXPECT_TRUE(holdsRagdoll(registry));
  }
}

TEST(RagdollAsset, AddingItsKeyAgainUpdatesItInPlace)
{
  AssetRegistry registry;
  addRig(registry);
  AssetScene scene;
  SceneManager sceneManager;

  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         addBlob(ragdollRecord(2.0f))));
  EXPECT_EQ(registry.getAssets().size(), 4u);
  ASSERT_NE(registry.ragdoll(ragdollRecord().uuid), nullptr);
  EXPECT_EQ(registry.ragdoll(ragdollRecord().uuid)->ragdoll, hipRagdoll("hip", 2.0f));

  registry.removeAsset(ragdollRecord().uuid);
  EXPECT_EQ(registry.ragdoll(ragdollRecord().uuid), nullptr);
  EXPECT_FALSE(ragdollForSkeleton(registry, skeletonRecord().uuid).has_value());
}

TEST(RagdollAsset, ABoneTheSkeletonLacksIsAcceptedAndTheCheckerWarns)
{
  const fixtures::Scene scene;
  const auto record = makeRagdollRecord(knight(), hipRagdoll("tail"));
  const auto check = [&](const AssetRecord& ragdoll) {
    const json assets = { { "skeletons", checkedList(skeletonRecord()) }, { "ragdolls", checkedList(ragdoll) } };

    return ProjectAssetChecker(scene.componentRegistry, false).check(assets);
  };

  AssetRegistry registry;
  registry.registerAsset(skeletonRecord());
  registry.registerAsset(record);
  EXPECT_NE(registry.ragdoll(record.uuid), nullptr);

  EXPECT_TRUE(check(ragdollRecord()).empty());

  const auto warned = check(record);
  ASSERT_EQ(warned.size(), 1u);
  EXPECT_TRUE(warned.front().warning);
  EXPECT_EQ(warned.front().path, "assets.ragdolls[0].body.bodies[0].bone");

  auto wrong = ragdollRecord();
  wrong.uuid = anotherUUID();
  const auto refused = check(wrong);
  ASSERT_EQ(refused.size(), 1u);
  EXPECT_FALSE(refused.front().warning);
  EXPECT_EQ(refused.front().message, "its uuid is not the one derived from its model");
}

TEST(RagdollAsset, AddingAndRemovingReplayWithUndoAndRedo)
{
  AssetScene scene;
  SceneManager sceneManager;
  edits::EditHistory history;
  AssetRegistry view;
  scene.assetRegistry.registerAsset(skeletonRecord());
  view.registerAsset(skeletonRecord());

  const auto blob = addBlob(ragdollRecord());
  const auto added = edits::commandForAddAsset(blob, scene.assetRegistry);
  ASSERT_TRUE(added.has_value());
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, blob));
  history.record(*added);
  EXPECT_EQ(added->describeForMenu(*scene.objectManager, &scene.assetRegistry), "Add Asset Ragdoll 6f9619ff");

  const auto broadcast = replication::addAssetBroadcast(scene.assetRegistry, sceneManager, blob);
  ASSERT_TRUE(broadcast.has_value());
  EXPECT_TRUE(replication::applyAssetBroadcast(view, sceneManager, scene.componentRegistry, *broadcast,
                                               LogCategory::client));
  EXPECT_TRUE(holdsRagdoll(view));

  const auto removal = replication::buildRemoveAsset(ragdollRecord().uuid);
  const auto removed = edits::commandForRemoveAsset(removal, scene.assetRegistry, sceneManager);
  ASSERT_TRUE(removed.has_value());
  ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, sceneManager, removal));
  history.record(*removed);

  const auto step = [&](const bool undo) {
    const auto outcome = undo ? history.undo(*scene.objectManager, &scene.assetRegistry)
                              : history.redo(*scene.objectManager, &scene.assetRegistry);
    ASSERT_EQ(outcome.result, edits::HistoryResult::applied);
    ASSERT_TRUE(outcome.messagePayload.has_value());
    if (outcome.messagePayload->getType() == net::MessageType::removeAsset)
    {
      ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, sceneManager,
                                                replication::unpackRemoveAsset(*outcome.messagePayload)));
      return;
    }

    ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                           replication::unpackAddAsset(*outcome.messagePayload)));
  };

  step(true);
  EXPECT_TRUE(holdsRagdoll(scene.assetRegistry));
  step(true);
  EXPECT_EQ(scene.assetRegistry.ragdoll(ragdollRecord().uuid), nullptr);
  step(false);
  EXPECT_TRUE(holdsRagdoll(scene.assetRegistry));
  step(false);
  EXPECT_EQ(scene.assetRegistry.ragdoll(ragdollRecord().uuid), nullptr);
}

TEST(RagdollAsset, ModelsSharingASkeletonShareItUntilTheLastOneGoes)
{
  AssetRegistry registry;
  addRig(registry);
  addSquire(registry);
  const Uuids rig{ clipRecord().uuid, ragdollRecord().uuid };
  Uuids all = rig;
  all.push_back(skeletonRecord().uuid);

  for (const auto& model : { knight(), squire() })
  {
    const auto skeleton = skeletonForModel(registry, model);
    ASSERT_TRUE(skeleton.has_value());
    EXPECT_EQ(ragdollForSkeleton(registry, *skeleton), ragdollRecord().uuid);
  }

  EXPECT_EQ(assetsRemovedWith(registry, skeletonRecord().uuid), rig);
  EXPECT_TRUE(assetsRemovedWith(registry, knight()).empty());
  EXPECT_TRUE(assetsRemovedWith(registry, squire()).empty());

  registry.removeAsset(knight());
  EXPECT_TRUE(holdsRagdoll(registry));
  EXPECT_EQ(assetsRemovedWith(registry, squire()), all);
  EXPECT_EQ(assetRemovalNote(registry, squire()),
            "Its skeleton, 1 animation clip and ragdoll are deleted with it.");
  EXPECT_EQ(assetRemovalNote(registry, skeletonRecord().uuid),
            "Its 1 animation clip and ragdoll are deleted with it.");

  registry.removeAsset(clipRecord().uuid);
  EXPECT_EQ(assetRemovalNote(registry, skeletonRecord().uuid), "Its ragdoll is deleted with it.");
}

TEST(RagdollAsset, OneUndoBringsADeletedRigBack)
{
  AssetScene scene;
  SceneManager scenes;
  edits::EditHistory history;
  addRig(scene.assetRegistry);
  const auto start = contents(scene.assetRegistry);

  auto removal = edits::assetRemoval(knight(), scene.assetRegistry, scenes);
  ASSERT_EQ(removal.commands.size(), 4u);
  for (const auto& op : removal.ops)
  {
    ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, scenes, op));
  }
  history.recordBatch(std::move(removal.commands));
  EXPECT_TRUE(scene.assetRegistry.getAssets().empty());

  const auto outcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(outcome.result, edits::HistoryResult::applied);
  for (const auto& message : outcome.messagePayloads)
  {
    EXPECT_TRUE(replication::applyAddAsset(scene.assetRegistry, scenes, scene.componentRegistry,
                                           replication::unpackAddAsset(message)));
  }

  EXPECT_EQ(contents(scene.assetRegistry), start);
}

TEST(RagdollAsset, ImportingTheModelAgainKeepsIt)
{
  AssetScene scene;
  SceneManager scenes;
  auto& registry = scene.assetRegistry;
  addRig(registry);
  const edits::RigModel model{ .uuid = knight(), .path = "models/knight.glb", .label = "knight" };

  const auto again = edits::planRigImport(registry, model, hipSkeleton("spine"), { clipNamed("walk") });
  ASSERT_FALSE(again.ops.empty());
  edits::applyAssetOps(registry, scenes, scene.componentRegistry, again.ops);

  EXPECT_EQ(registry.skeleton(skeletonRecord().uuid)->skeleton.findBone("spine"), 0);
  EXPECT_EQ(registry.getByUUID(clipRecord().uuid), nullptr);
  EXPECT_TRUE(holdsRagdoll(registry));

  const auto clips = edits::planClipImport(registry, skeletonRecord().uuid, { clipNamed("ragdoll") });
  ASSERT_FALSE(clips.ops.empty());
  edits::applyAssetOps(registry, scenes, scene.componentRegistry, clips.ops);

  EXPECT_NE(registry.animationClip(clipRecord().uuid), nullptr);
  EXPECT_TRUE(holdsRagdoll(registry));
}
