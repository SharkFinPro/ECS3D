#include <gtest/gtest.h>

#include "AssetBroadcast.h"
#include "AssetDisplay.h"
#include "LogEntry.h"
#include "ProjectAssetChecker.h"
#include "ProjectPacker.h"
#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "animation/AnimationCodec.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRecordValidation.h"
#include "assets/AssetRegistry.h"
#include "edits/AssetWireType.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace {
  using json = nlohmann::json;
  using namespace recordEditsFixtures;

  uuids::uuid model()
  {
    return uuids::uuid::from_string("6f9619ff-8b86-4d01-b42d-00cf4fc964ff").value();
  }

  Skeleton hipSkeleton(const std::string& bone = "hip")
  {
    return Skeleton::create({ Bone{ .name = bone } }).value();
  }

  AnimationClip clipNamed(const std::string& name, const float duration = 1.0f)
  {
    const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };

    return { .name = name, .duration = duration, .tracks = { track } };
  }

  AssetRecord skeletonRecord()
  {
    return makeSkeletonRecord(model(), hipSkeleton());
  }

  AssetRecord walkRecord(const float duration = 1.0f)
  {
    return makeClipRecord(model(), clipNamed("walk", duration));
  }

  AssetRegistry rig()
  {
    AssetRegistry registry;
    registry.registerAsset(skeletonRecord());
    registry.registerAsset(walkRecord());

    return registry;
  }

  json addBlob(const AssetRecord& record)
  {
    return { { "assetType", edits::assetTypeToWireString(record.type) }, { "uuid", uuidString(record.uuid) },
             { "name", record.path }, { "body", record.body } };
  }

  bool holdsRig(const AssetRegistry& registry)
  {
    const auto skeleton = registry.skeleton(skeletonRecord().uuid);
    const auto clip = registry.animationClip(walkRecord().uuid);

    return skeleton && skeleton->model == model() && skeleton->skeleton.findBone("hip") == 0 && clip &&
           clip->skeleton == skeletonRecord().uuid && clip->clip.name == "walk";
  }

  void expectSameRig(const AssetRegistry& copy)
  {
    EXPECT_TRUE(holdsRig(copy));
    ASSERT_NE(copy.getByUUID(walkRecord().uuid), nullptr);
    EXPECT_EQ(copy.getByUUID(walkRecord().uuid)->path, walkRecord().path);
    EXPECT_EQ(copy.getByUUID(walkRecord().uuid)->displayName, "Stroll");
  }

  std::string withBody(const AssetRecord& record, const std::function<void(json&)>& change)
  {
    auto body = json::parse(record.body);
    change(body);

    return body.dump();
  }

  struct Case {
    const char* reason;
    AssetType type;
    std::function<void(AssetRecord&)> breakIt;
  };

  std::function<void(AssetRecord&)> inBody(const std::function<void(json&)>& change)
  {
    return [change](AssetRecord& record) { record.body = withBody(record, change); };
  }

  std::vector<Case> unusableCases()
  {
    const std::string nil = uuidString(uuids::uuid{});
    const auto skeleton = AssetType::Skeleton;
    const auto clip = AssetType::AnimationClip;

    return {
      { "does not parse", skeleton, [](AssetRecord& record) { record.body = "nope"; } },
      { "not a version 1 skeleton", skeleton, inBody([](json& b) { b["bones"] = 3; }) },
      { "names no model", skeleton, inBody([](json& b) { b.erase("model"); }) },
      { "names no model", skeleton, inBody([](json& b) { b["model"] = "x"; }) },
      { "names no model", skeleton, inBody([nil](json& b) { b["model"] = nil; }) },
      { "not the one derived", skeleton, [](AssetRecord& record) { record.uuid = anotherUUID(); } },
      { "not the key", skeleton, [](AssetRecord& record) { record.path = "Rig"; } },
      { "the duration is not a time", clip, inBody([](json& b) { b["duration"] = -1; }) },
      { "has no name", clip, [](AssetRecord& record) { record = makeClipRecord(model(), clipNamed("")); } },
      { "names no skeleton", clip, inBody([](json& b) { b.erase("skeleton"); }) },
      { "names no skeleton", clip, inBody([nil](json& b) { b["skeleton"] = nil; }) },
      { "there is no skeleton", clip, inBody([](json& b) { b["skeleton"] = uuidString(someOtherUUID()); }) },
      { "not the one derived", clip, [](AssetRecord& record) { record.uuid = anotherUUID(); } },
      { "not the key", clip, [](AssetRecord& record) { record.path = "walk"; } }
    };
  }

  json checkedList(const std::vector<AssetRecord>& records)
  {
    json list = json::array();
    for (const auto& record : records)
    {
      list.push_back({ { "name", record.path }, { "uuid", uuidString(record.uuid) },
                       { "body", json::parse(record.body) } });
    }

    return list;
  }
}

TEST(AnimationAssets, IdsAreTheNameBasedUuidsOfTheModel)
{
  EXPECT_EQ(uuidString(animationAssetId(model(), "skeleton")), "6ad31e93-62ce-5433-a23b-7d27da4881ef");
  EXPECT_EQ(uuidString(animationAssetId(model(), "clip:walk")), "2c81f7f9-512c-5b44-8187-a993b93b9512");
  EXPECT_EQ(skeletonRecord().uuid, animationAssetId(model(), "skeleton"));
  EXPECT_EQ(walkRecord().uuid, animationAssetId(model(), "clip:walk"));
  EXPECT_EQ(skeletonRecord().path, uuidString(model()) + "/skeleton");
  EXPECT_EQ(walkRecord().path, uuidString(skeletonRecord().uuid) + "/walk");
}

TEST(AnimationAssets, AProjectAndASnapshotKeepBothRecords)
{
  auto registry = rig();
  registry.renameAsset(walkRecord().uuid, "Stroll");

  const auto saved = registry.serialize();
  ASSERT_EQ(saved.at("skeletons").size(), 1u);
  ASSERT_EQ(saved.at("animationClips").size(), 1u);

  AssetRegistry fromFile;
  fromFile.loadFromJSON(saved);
  expectSameRig(fromFile);

  net::Message message(net::MessageType::snapshot);
  registry.pack(message);
  AssetRegistry fromWire;
  net::MessageReader reader(message);
  fromWire.unpack(reader);
  expectSameRig(fromWire);
}

TEST(AnimationAssets, UnpackingSeveralRigsKeepsEveryClip)
{
  constexpr int rigs = 20;
  AssetRegistry registry;
  for (int i = 0; i < rigs; ++i)
  {
    const auto owner = animationAssetId(model(), std::to_string(i));
    registry.registerAsset(makeSkeletonRecord(owner, hipSkeleton()));
    registry.registerAsset(makeClipRecord(owner, clipNamed("walk")));
  }
  ASSERT_EQ(registry.getAssets().size(), 2u * rigs);

  net::Message message(net::MessageType::snapshot);
  registry.pack(message);
  AssetRegistry fromWire;
  net::MessageReader reader(message);
  fromWire.unpack(reader);
  EXPECT_EQ(fromWire.getAssets().size(), 2u * rigs);

  AssetRegistry fromFile;
  fromFile.loadFromJSON(registry.serialize());
  EXPECT_EQ(fromFile.getAssets().size(), 2u * rigs);
}

TEST(AnimationAssets, AnUnusableRecordIsRefusedWithItsReason)
{
  for (const auto& [reason, type, breakIt] : unusableCases())
  {
    SCOPED_TRACE(reason);
    const bool isSkeleton = type == AssetType::Skeleton;
    AssetRegistry registry;
    if (!isSkeleton)
    {
      registry.registerAsset(skeletonRecord());
    }

    const auto good = isSkeleton ? skeletonRecord() : walkRecord();
    auto bad = good;
    breakIt(bad);
    const auto before = registry.getAssets().size();

    EXPECT_NE(animationRecordProblem(registry, bad).value_or("").find(reason), std::string::npos);
    registry.registerAsset(bad);
    EXPECT_EQ(registry.getAssets().size(), before);

    EXPECT_FALSE(animationRecordProblem(registry, good).has_value());
    registry.registerAsset(good);
    EXPECT_EQ(registry.getAssets().size(), before + 1);
  }
}

TEST(AnimationAssets, AClipNameMayBeAsLongAsAnAddCanCarry)
{
  auto registry = rig();
  const auto keyLength = makeClipRecord(model(), clipNamed("")).path.size();
  const std::string longest(maxAssetNameLength - keyLength, 'a');

  EXPECT_FALSE(animationRecordProblem(registry, makeClipRecord(model(), clipNamed(longest))).has_value());
  EXPECT_TRUE(animationRecordProblem(registry, makeClipRecord(model(), clipNamed(longest + "a"))).has_value());
}

TEST(AnimationAssets, ABodyReplacedInPlaceUpdatesTheParsedClipAndARefusedOneDoesNot)
{
  auto registry = rig();
  AssetScene scene;
  SceneManager sceneManager;
  const auto add = [&](const AssetRecord& record) {
    return replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, addBlob(record));
  };

  EXPECT_TRUE(add(walkRecord(2.0f)));
  ASSERT_NE(registry.animationClip(walkRecord().uuid), nullptr);
  EXPECT_EQ(registry.animationClip(walkRecord().uuid)->clip.duration, 2.0f);

  auto broken = walkRecord(3.0f);
  broken.body = withBody(broken, [](json& body) { body["sampleRate"] = 0; });
  EXPECT_FALSE(add(broken));
  EXPECT_EQ(registry.getByUUID(walkRecord().uuid)->body, walkRecord(2.0f).body);
  EXPECT_EQ(registry.animationClip(walkRecord().uuid)->clip.duration, 2.0f);

  EXPECT_TRUE(add(makeSkeletonRecord(model(), hipSkeleton("pelvis"))));
  EXPECT_EQ(registry.skeleton(skeletonRecord().uuid)->skeleton.findBone("pelvis"), 0);
}

TEST(AnimationAssets, RemovingAndClearingDropTheParsedObjects)
{
  auto registry = rig();
  ASSERT_TRUE(holdsRig(registry));

  registry.removeAsset(walkRecord().uuid);
  EXPECT_EQ(registry.animationClip(walkRecord().uuid), nullptr);
  EXPECT_NE(registry.skeleton(skeletonRecord().uuid), nullptr);
  EXPECT_EQ(skeletonForModel(registry, model()), skeletonRecord().uuid);

  registry.clear();
  EXPECT_EQ(registry.skeleton(skeletonRecord().uuid), nullptr);
  EXPECT_FALSE(skeletonForModel(registry, model()).has_value());
}

TEST(AnimationAssets, AddingAndRemovingUndoAndRedo)
{
  AssetScene scene;
  SceneManager sceneManager;
  edits::EditHistory history;
  scene.assetRegistry.registerAsset(skeletonRecord());

  const auto blob = addBlob(walkRecord());
  const auto added = edits::commandForAddAsset(blob, scene.assetRegistry);
  ASSERT_TRUE(added.has_value());
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, blob));
  history.record(*added);
  EXPECT_EQ(added->describeForMenu(*scene.objectManager, &scene.assetRegistry), "Add Asset walk");

  const auto removal = replication::buildRemoveAsset(walkRecord().uuid);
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
  EXPECT_NE(scene.assetRegistry.animationClip(walkRecord().uuid), nullptr);
  step(true);
  EXPECT_EQ(scene.assetRegistry.animationClip(walkRecord().uuid), nullptr);
  step(false);
  EXPECT_NE(scene.assetRegistry.animationClip(walkRecord().uuid), nullptr);
  step(false);
  EXPECT_EQ(scene.assetRegistry.animationClip(walkRecord().uuid), nullptr);
}

TEST(AnimationAssets, ARefusedRecordIsNotRecordedForUndo)
{
  AssetRegistry view;

  EXPECT_FALSE(edits::commandForAddAsset(addBlob(walkRecord()), view).has_value());
  view.registerAsset(skeletonRecord());
  EXPECT_TRUE(edits::commandForAddAsset(addBlob(walkRecord()), view).has_value());
}

TEST(AnimationAssets, ABroadcastAddAndRemoveReachAView)
{
  const auto other = animationAssetId(model(), "other");
  AssetScene scene;
  SceneManager sceneManager;
  AssetRegistry server;
  AssetRegistry view;

  const auto receive = [&](const std::optional<net::Message>& message) {
    ASSERT_TRUE(message.has_value());
    EXPECT_TRUE(replication::applyAssetBroadcast(view, sceneManager, scene.componentRegistry, *message,
                                                 LogCategory::client));
  };

  const std::vector<AssetRecord> records = { skeletonRecord(), walkRecord(), makeSkeletonRecord(other, hipSkeleton()),
                                             makeClipRecord(other, clipNamed("walk")) };
  for (const auto& record : records)
  {
    const auto blob = addBlob(record);
    ASSERT_TRUE(replication::applyAddAsset(server, sceneManager, scene.componentRegistry, blob));
    receive(replication::addAssetBroadcast(server, sceneManager, blob));
  }

  EXPECT_EQ(view.getAssets().size(), 4u);
  EXPECT_TRUE(holdsRig(view));
  EXPECT_NE(view.animationClip(records.back().uuid), nullptr);

  const auto removal = replication::buildRemoveAsset(walkRecord().uuid);
  receive(replication::removeAssetBroadcast(server, removal));
  EXPECT_EQ(view.animationClip(walkRecord().uuid), nullptr);
  EXPECT_EQ(view.getAssets().size(), 3u);
}

TEST(AnimationAssets, ClipsOfASkeletonComeSortedByNameAndLabelsShowIt)
{
  auto registry = rig();
  registry.registerAsset(makeClipRecord(model(), clipNamed("run")));
  registry.registerAsset(makeClipRecord(model(), clipNamed("arm/wave")));
  const auto other = animationAssetId(model(), "other");
  registry.registerAsset(makeSkeletonRecord(other, hipSkeleton()));
  registry.registerAsset(makeClipRecord(other, clipNamed("jump")));

  const std::vector<uuids::uuid> expected = { animationAssetId(model(), "clip:arm/wave"),
                                              animationAssetId(model(), "clip:run"), walkRecord().uuid };
  EXPECT_EQ(clipsForSkeleton(registry, skeletonRecord().uuid), expected);

  const auto label = [&](const uuids::uuid& uuid) { return assetDisplay::name(*registry.getByUUID(uuid)); };
  EXPECT_EQ(label(expected.front()), "arm/wave");
  EXPECT_EQ(label(skeletonRecord().uuid), "Skeleton 6f9619ff");
}

TEST(AnimationAssets, TheProjectCheckerSaysWhatTheRegistryWouldRefuse)
{
  const fixtures::Scene scene;
  const auto check = [&](const std::vector<AssetRecord>& skeletons, const std::vector<AssetRecord>& clips) {
    const json assets = { { "skeletons", checkedList(skeletons) }, { "animationClips", checkedList(clips) } };

    return ProjectAssetChecker(scene.componentRegistry, false).check(assets);
  };

  EXPECT_TRUE(check({ skeletonRecord() }, { walkRecord() }).empty());

  const auto orphan = check({}, { walkRecord() });
  ASSERT_EQ(orphan.size(), 1u);
  EXPECT_EQ(orphan.front().message, "there is no skeleton " + uuidString(skeletonRecord().uuid));

  auto wrong = walkRecord();
  wrong.uuid = anotherUUID();
  const auto mismatch = check({ skeletonRecord() }, { wrong });
  ASSERT_EQ(mismatch.size(), 1u);
  EXPECT_EQ(mismatch.front().message, "its uuid is not the one derived from its model");

  auto extra = skeletonRecord();
  extra.body = withBody(extra, [](json& body) { body["bones"][0]["length"] = 1; });
  EXPECT_EQ(check({ extra }, { walkRecord() }).size(), 1u);
}

TEST(AnimationAssets, AProjectSnapshotCarriesThem)
{
  const fixtures::Scene scene;
  auto assets = rig();
  SceneManager scenes;

  net::Message message(net::MessageType::snapshot);
  ProjectPacker(&assets, &scenes, scene.componentRegistry, nullptr).pack(message);

  AssetRegistry viewAssets;
  SceneManager viewScenes;
  ProjectPacker(&viewAssets, &viewScenes, scene.componentRegistry, nullptr).unpack(message);

  EXPECT_TRUE(holdsRig(viewAssets));
}
