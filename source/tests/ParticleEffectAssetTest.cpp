#include <gtest/gtest.h>

#include "assets/AssetRegistry.h"
#include "Replication.h"
#include "TestScene.h"
#include "RecordEditsFixtures.h"
#include "assets/AssetRecordValidation.h"
#include "edits/AssetWireType.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "particles/ParticleEffect.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using json = nlohmann::json;
  using namespace recordEditsFixtures;

  std::string effectBody(const std::string& layerName, const float rate = 10.0f)
  {
    const json layer = { { "name", layerName }, { "rate", rate } };

    return json{ { "version", 1 }, { "layers", json::array({ layer }) } }.dump();
  }

  AssetRecord effectRecord(const uuids::uuid& uuid, const std::string& name, const std::string& body)
  {
    return { .uuid = uuid, .type = AssetType::ParticleEffect, .path = name, .body = body };
  }

  json addBlob(const uuids::uuid& uuid, const std::string& name, const std::string& body)
  {
    return { { "assetType", "particleEffect" }, { "uuid", uuidString(uuid) }, { "name", name }, { "body", body } };
  }
}

TEST(ParticleEffectAsset, RegistersAValidEffectAndParsesIt)
{
  AssetRegistry registry;
  registry.registerAsset(effectRecord(someOtherUUID(), "Fire", effectBody("Flames", 25.0f)));

  const auto* record = registry.getByUUID(someOtherUUID());
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->type, AssetType::ParticleEffect);
  EXPECT_EQ(record->path, "Fire");

  const auto effect = registry.particleEffect(someOtherUUID());
  ASSERT_NE(effect, nullptr);
  ASSERT_EQ(effect->layers.size(), 1u);
  EXPECT_EQ(effect->layers.at(0).name, "Flames");
  EXPECT_FLOAT_EQ(effect->layers.at(0).rate, 25.0f);
}

TEST(ParticleEffectAsset, ReRegisteringTheNameUpdatesTheBodyKeepsTheUuidAndRefreshesTheCache)
{
  AssetRegistry registry;
  registry.registerAsset(effectRecord(someOtherUUID(), "Fire", effectBody("Old")));
  ASSERT_EQ(registry.particleEffect(someOtherUUID())->layers.at(0).name, "Old");

  const auto versionBefore = registry.getVersion();
  registry.registerAsset(effectRecord(anotherUUID(), "Fire", effectBody("New")));

  EXPECT_EQ(registry.getByUUID(anotherUUID()), nullptr);
  ASSERT_NE(registry.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(registry.getByUUID(someOtherUUID())->body, effectBody("New"));
  EXPECT_GT(registry.getVersion(), versionBefore);
  EXPECT_EQ(registry.particleEffect(someOtherUUID())->layers.at(0).name, "New");
}

TEST(ParticleEffectAsset, AnUnloadableBodyIsRefusedAndAValidOneIsNot)
{
  AssetRegistry registry;
  registry.registerAsset(effectRecord(someOtherUUID(), "Good", effectBody("Layer")));
  EXPECT_NE(registry.getByUUID(someOtherUUID()), nullptr);

  registry.registerAsset(effectRecord(anotherUUID(), "NotJson", "this is not json"));
  EXPECT_EQ(registry.getByPath("NotJson"), nullptr);

  registry.registerAsset(effectRecord(anotherUUID(), "Array", "[1,2,3]"));
  EXPECT_EQ(registry.getByPath("Array"), nullptr);

  registry.registerAsset(effectRecord(anotherUUID(), "NoLayers", R"({"version":1})"));
  EXPECT_EQ(registry.getByPath("NoLayers"), nullptr);

  registry.registerAsset(effectRecord(anotherUUID(), "Empty", ""));
  EXPECT_EQ(registry.getByPath("Empty"), nullptr);
}

TEST(ParticleEffectAsset, ABadUpdateNeverOverwritesAGoodBody)
{
  AssetRegistry registry;
  registry.registerAsset(effectRecord(someOtherUUID(), "Fire", effectBody("Good")));

  const auto versionBefore = registry.getVersion();
  registry.registerAsset(effectRecord(anotherUUID(), "Fire", "garbage"));

  EXPECT_EQ(registry.getByUUID(someOtherUUID())->body, effectBody("Good"));
  EXPECT_EQ(registry.getVersion(), versionBefore);
  EXPECT_EQ(registry.particleEffect(someOtherUUID())->layers.at(0).name, "Good");
}

TEST(ParticleEffectAsset, ABodyThatOnlyNeedsClampingIsAccepted)
{
  AssetRegistry registry;
  const std::string body = effectBody("Hot", 1.0e9f);
  registry.registerAsset(effectRecord(someOtherUUID(), "Hot", body));

  ASSERT_NE(registry.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(registry.getByUUID(someOtherUUID())->body, body);

  const auto effect = registry.particleEffect(someOtherUUID());
  ASSERT_NE(effect, nullptr);
  EXPECT_FLOAT_EQ(effect->layers.at(0).rate, ParticleLayer::maxRate);
}

TEST(ParticleEffectAsset, ParticleEffectIsNullForAnUnknownUuidAndForOtherTypes)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab, .path = "Block",
                           .body = oldPrefabBody });
  registry.registerAsset(effectRecord(anotherUUID(), "Fire", effectBody("Layer")));

  EXPECT_NE(registry.particleEffect(anotherUUID()), nullptr);
  EXPECT_EQ(registry.particleEffect(someOtherUUID()), nullptr);
  const auto unknown = uuids::uuid::from_string("00000000-0000-0000-0000-0000000000ff").value();
  EXPECT_EQ(registry.particleEffect(unknown), nullptr);
}

TEST(ParticleEffectAsset, APrefabAndAnEffectCannotShareAName)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab, .path = "Shared",
                           .body = oldPrefabBody });
  registry.registerAsset(effectRecord(anotherUUID(), "Shared", effectBody("Layer")));

  EXPECT_EQ(registry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(registry.getByPath("Shared")->type, AssetType::Prefab);

  AssetRegistry reversed;
  reversed.registerAsset(effectRecord(anotherUUID(), "Shared", effectBody("Layer")));
  reversed.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab, .path = "Shared",
                          .body = oldPrefabBody });

  EXPECT_EQ(reversed.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(reversed.getByPath("Shared")->type, AssetType::ParticleEffect);
  EXPECT_EQ(reversed.getByPath("Shared")->body, effectBody("Layer"));
}

TEST(ParticleEffectAsset, ARemovedEffectIsGoneAndItsNameCanBeReRegisteredUnderANewUuid)
{
  AssetRegistry registry;
  registry.registerAsset(effectRecord(someOtherUUID(), "Fire", effectBody("First")));
  ASSERT_NE(registry.particleEffect(someOtherUUID()), nullptr);

  registry.removeAsset(someOtherUUID());
  EXPECT_EQ(registry.particleEffect(someOtherUUID()), nullptr);

  registry.registerAsset(effectRecord(anotherUUID(), "Fire", effectBody("Second")));
  EXPECT_EQ(registry.particleEffect(someOtherUUID()), nullptr);
  EXPECT_EQ(registry.particleEffect(anotherUUID())->layers.at(0).name, "Second");

  registry.clear();
  EXPECT_EQ(registry.particleEffect(anotherUUID()), nullptr);
}

TEST(ParticleEffectAsset, SerializeAndSnapshotRoundTripsKeepEveryField)
{
  AssetRegistry original;
  original.registerAsset(effectRecord(someOtherUUID(), "Fire", effectBody("Flames", 40.0f)));
  original.renameAsset(someOtherUUID(), "Campfire");

  const auto serialized = original.serialize();
  ASSERT_TRUE(serialized.contains("particleEffects"));
  ASSERT_EQ(serialized.at("particleEffects").size(), 1u);
  EXPECT_TRUE(serialized.at("particleEffects").at(0).at("body").is_object());

  AssetRegistry fromJson;
  fromJson.loadFromJSON(serialized);

  net::Message message(net::MessageType::snapshot);
  original.pack(message);
  net::MessageReader reader(message);
  AssetRegistry fromWire;
  fromWire.unpack(reader);

  for (const auto* registry : { &fromJson, &fromWire })
  {
    const auto* record = registry->getByUUID(someOtherUUID());
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->type, AssetType::ParticleEffect);
    EXPECT_EQ(record->path, "Fire");
    EXPECT_EQ(record->displayName, "Campfire");
    EXPECT_EQ(json::parse(record->body), json::parse(effectBody("Flames", 40.0f)));
    EXPECT_FLOAT_EQ(registry->particleEffect(someOtherUUID())->layers.at(0).rate, 40.0f);
  }
}

TEST(ParticleEffectAsset, AnOlderProjectWithoutTheKeyStillLoads)
{
  AssetRegistry registry;
  registry.loadFromJSON({ { "prefabs", json::array() } });
  EXPECT_TRUE(registry.getAssets().empty());
}

TEST(ParticleEffectAsset, TheWireStringRoundTrips)
{
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::ParticleEffect), "particleEffect");
  EXPECT_EQ(edits::assetTypeFromWireString("particleEffect"), AssetType::ParticleEffect);
}

TEST(ParticleEffectAsset, AddAssetValidationRefusesAnUnloadableBody)
{
  EXPECT_FALSE(refuseAddedAssetReason(addBlob(someOtherUUID(), "Fire", effectBody("Layer"))).has_value());
  EXPECT_FALSE(refuseAddedAssetReason(addBlob(someOtherUUID(), "Fire", effectBody("Hot", 1.0e9f))).has_value());

  const std::vector<std::string> bodies = { "nope", "[]", R"({"version":1})", "" };
  for (const auto& body : bodies)
  {
    const auto reason = refuseAddedAssetReason(addBlob(someOtherUUID(), "Fire", body));
    ASSERT_TRUE(reason.has_value()) << body;
    EXPECT_EQ(*reason, "its body is not a particle effect");
  }
}

TEST(ParticleEffectAsset, ApplyAddAssetAddsThenReplacesInPlaceAndRefusesAForeignName)
{
  AssetScene scene;
  SceneManager sceneManager;

  EXPECT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         addBlob(someOtherUUID(), "Fire", effectBody("One"))));
  ASSERT_NE(scene.assetRegistry.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "One");

  EXPECT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         addBlob(anotherUUID(), "Fire", effectBody("Two"))));
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "Two");

  scene.assetRegistry.registerAsset({ .uuid = anotherUUID(), .type = AssetType::Prefab, .path = "Block",
                                      .body = oldPrefabBody });
  EXPECT_FALSE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                          addBlob(someOtherUUID(), "Block", effectBody("Three"))));
  EXPECT_EQ(scene.assetRegistry.getByPath("Block")->type, AssetType::Prefab);

  EXPECT_FALSE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                          addBlob(someOtherUUID(), "Fire", "nope")));
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "Two");
}

TEST(ParticleEffectAsset, RecordingAnAddOverAnExistingNameReplacesAndUndoRestoresTheOldBody)
{
  AssetScene scene;
  SceneManager sceneManager;
  const std::string oldBody = effectBody("Old");
  const std::string newBody = effectBody("New");

  scene.assetRegistry.registerAsset(effectRecord(someOtherUUID(), "Fire", oldBody));

  const auto blob = addBlob(anotherUUID(), "Fire", newBody);
  const auto command = edits::commandForAddAsset(blob, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::replaceAsset(someOtherUUID(), AssetType::ParticleEffect, "Fire", "",
                                                       oldBody, "Fire", "", newBody));

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, blob);
  ASSERT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, newBody);

  edits::EditHistory history;
  history.record(*command);

  const auto undoOutcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(undoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(undoOutcome.messagePayload.has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                             replication::unpackAddAsset(*undoOutcome.messagePayload));
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, oldBody);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "Old");
}

TEST(ParticleEffectAsset, AnEffectOpOverAPrefabNameIsNotRecorded)
{
  AssetScene scene;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab, .path = "Block",
                                      .body = oldPrefabBody });

  const auto overPrefab = addBlob(anotherUUID(), "Block", effectBody("Layer"));
  const auto free = addBlob(anotherUUID(), "Free", effectBody("Layer"));

  EXPECT_FALSE(edits::commandForAddAsset(overPrefab, scene.assetRegistry).has_value());
  EXPECT_TRUE(edits::commandForAddAsset(free, scene.assetRegistry).has_value());
}

TEST(ParticleEffectAsset, UndoingAReplaceRestoresTheOldEffectAndRedoReappliesTheNewOne)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset(effectRecord(someOtherUUID(), "Fire", effectBody("Old")));

  const auto blob = addBlob(anotherUUID(), "Fire", effectBody("New"));
  const auto command = edits::commandForAddAsset(blob, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, blob);

  edits::EditHistory history;
  history.record(*command);

  const auto undoOutcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(undoOutcome.result, edits::HistoryResult::applied);
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                             replication::unpackAddAsset(*undoOutcome.messagePayload));
  ASSERT_NE(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "Old");

  const auto redoOutcome = history.redo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(redoOutcome.result, edits::HistoryResult::applied);
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                             replication::unpackAddAsset(*redoOutcome.messagePayload));
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, effectBody("New"));
  ASSERT_NE(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "New");
}

TEST(ParticleEffectAsset, UndoingTheAddOfANewEffectRemovesItAndRedoRestoresIt)
{
  AssetScene scene;
  SceneManager sceneManager;

  const auto blob = addBlob(someOtherUUID(), "Fire", effectBody("Flames"));
  const auto command = edits::commandForAddAsset(blob, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::addAsset(someOtherUUID(), AssetType::ParticleEffect, "Fire", "",
                                                   effectBody("Flames")));

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, blob);
  ASSERT_NE(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);

  edits::EditHistory history;
  history.record(*command);

  const auto undoOutcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(undoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(undoOutcome.messagePayload.has_value());
  EXPECT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, sceneManager,
                                            replication::unpackRemoveAsset(*undoOutcome.messagePayload)));
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);

  const auto redoOutcome = history.redo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(redoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(redoOutcome.messagePayload.has_value());
  EXPECT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         replication::unpackAddAsset(*redoOutcome.messagePayload)));
  ASSERT_NE(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "Flames");
}

TEST(ParticleEffectAsset, UndoingTheRemovalOfAnEffectRestoresItsUuidBodyAndDisplayName)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset(effectRecord(someOtherUUID(), "Fire", effectBody("Flames")));
  scene.assetRegistry.renameAsset(someOtherUUID(), "Campfire");

  const auto op = replication::buildRemoveAsset(someOtherUUID());
  const auto command = edits::commandForRemoveAsset(op, scene.assetRegistry, sceneManager);
  ASSERT_TRUE(command.has_value());
  ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, sceneManager, op));
  ASSERT_EQ(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);

  edits::EditHistory history;
  history.record(*command);

  const auto undoOutcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(undoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(undoOutcome.messagePayload.has_value());
  EXPECT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         replication::unpackAddAsset(*undoOutcome.messagePayload)));

  const auto* restored = scene.assetRegistry.getByUUID(someOtherUUID());
  ASSERT_NE(restored, nullptr);
  EXPECT_EQ(restored->type, AssetType::ParticleEffect);
  EXPECT_EQ(restored->path, "Fire");
  EXPECT_EQ(restored->body, effectBody("Flames"));
  EXPECT_EQ(restored->displayName, "Campfire");
  ASSERT_NE(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.particleEffect(someOtherUUID())->layers.at(0).name, "Flames");
}

TEST(ParticleEffectAsset, ASceneAndAPrefabCannotTakeAnEffectName)
{
  AssetScene scene;
  SceneManager sceneManager;
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         addBlob(someOtherUUID(), "Shared", effectBody("Flames"))));

  const json sceneBlob = { { "assetType", "scene" }, { "uuid", uuidString(anotherUUID()) }, { "name", "Shared" } };
  EXPECT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, sceneBlob));
  const auto* sceneRecord = scene.assetRegistry.getByUUID(anotherUUID());
  ASSERT_NE(sceneRecord, nullptr);
  EXPECT_EQ(sceneRecord->type, AssetType::Scene);
  EXPECT_EQ(sceneRecord->path, "Shared (2)");

  const json prefabBlob = { { "assetType", "prefab" }, { "uuid", uuidString(someOtherUUID()) },
                            { "name", "Shared" }, { "body", oldPrefabBody } };
  EXPECT_FALSE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, prefabBlob));
  EXPECT_EQ(scene.assetRegistry.getByPath("Shared")->type, AssetType::ParticleEffect);
  EXPECT_EQ(scene.assetRegistry.getByPath("Shared")->body, effectBody("Flames"));
  EXPECT_NE(scene.assetRegistry.particleEffect(someOtherUUID()), nullptr);
}

TEST(ParticleEffectAsset, LoadingAProjectKeepsLoadableEffectsAndDropsOnesWhoseBodyNoLongerLoads)
{
  const auto entry = [](const uuids::uuid& uuid, const std::string& name, const json& body) {
    return json{ { "name", name }, { "uuid", uuidString(uuid) }, { "body", body } };
  };
  const json project = { { "particleEffects", json::array({
    entry(someOtherUUID(), "Good", json::parse(effectBody("Flames"))),
    entry(anotherUUID(), "Broken", json{ { "version", 1 }, { "layers", json::array() } }) }) } };

  AssetRegistry registry;
  registry.loadFromJSON(project);

  EXPECT_NE(registry.particleEffect(someOtherUUID()), nullptr);
  EXPECT_EQ(registry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(registry.getAssets().size(), 1u);
  EXPECT_EQ(registry.serialize().at("particleEffects").size(), 1u);
}
