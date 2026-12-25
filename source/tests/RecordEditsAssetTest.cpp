#include <gtest/gtest.h>

#include "TestScene.h"
#include "Replication.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "assets/AssetRegistry.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"
#include "objects/components/Component.h"
#include <Protocol.h>
#include "RecordEditsFixtures.h"
#include <cstddef>
#include <cstdint>

#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using namespace recordEditsFixtures;
}

// --- Assets: a new uuid is an addition, a uuid the registry already holds is a replacement.

TEST(RecordEdits, AddAssetOverANewUUIDRecordsAnAddAsset)
{
  AssetScene scene;

  const nlohmann::json asset = {
    { "assetType", "model" },
    { "uuid", uuidString(someOtherUUID()) },
    { "path", "models/thing.obj" }
  };

  const auto command = edits::commandForAddAsset(asset, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::addAsset(someOtherUUID(), AssetType::Model,
                                                   "models/thing.obj", "", ""));
}

TEST(RecordEdits, AddAssetRecordsNothingForARecordTheRegistryWouldRefuse)
{
  AssetScene scene;

  const auto model = [](const std::string& path) {
    return nlohmann::json{ { "assetType", "model" }, { "uuid", uuidString(someOtherUUID()) }, { "path", path } };
  };
  nlohmann::json longName = { { "assetType", "prefab" }, { "uuid", uuidString(someOtherUUID()) },
                              { "name", std::string(257, 'n') }, { "body", newPrefabBody } };
  nlohmann::json atCap = longName;
  atCap["name"] = std::string(256, 'n');

  EXPECT_FALSE(edits::commandForAddAsset(model("C:\\x.glb"), scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForAddAsset(model("../x.glb"), scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForAddAsset(model(""), scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForAddAsset(longName, scene.assetRegistry).has_value());
  EXPECT_TRUE(edits::commandForAddAsset(atCap, scene.assetRegistry).has_value());
  EXPECT_TRUE(edits::commandForAddAsset(model("models/ok.glb"), scene.assetRegistry).has_value());
}

TEST(RecordEdits, AddAssetOverAnExistingUUIDRecordsAReplaceAssetCarryingTheOldBody)
{
  AssetScene scene;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const nlohmann::json asset = {
    { "assetType", "prefab" },
    { "uuid", uuidString(someOtherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };

  const auto command = edits::commandForAddAsset(asset, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::replaceAsset(someOtherUUID(), AssetType::Prefab, "Block", "",
                                                       oldPrefabBody, "Block", "", newPrefabBody));
}

TEST(RecordEdits, AddAssetOverAUUIDHeldUnderAnotherTypeIsNotRecorded)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Model,
                                      .path = "models/thing.obj" });
  scene.assetRegistry.registerAsset({ .uuid = anotherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const nlohmann::json prefabOverModel = {
    { "assetType", "prefab" },
    { "uuid", uuidString(someOtherUUID()) },
    { "name", "Crate" },
    { "body", newPrefabBody }
  };

  const std::string effectBody = R"({"version":1,"layers":[{"name":"Spark","rate":10.0}]})";
  const nlohmann::json effectOverPrefab = {
    { "assetType", "particleEffect" },
    { "uuid", uuidString(anotherUUID()) },
    { "name", "Fire" },
    { "body", effectBody }
  };

  EXPECT_FALSE(edits::commandForAddAsset(prefabOverModel, scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForAddAsset(effectOverPrefab, scene.assetRegistry).has_value());

  // Recording nothing has to match what the registry does with those ops: nothing.
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, prefabOverModel);
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, effectOverPrefab);

  ASSERT_NE(scene.assetRegistry.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->type, AssetType::Model);
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->path, "models/thing.obj");
  EXPECT_EQ(scene.assetRegistry.getByPath("Crate"), nullptr);
  ASSERT_NE(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID())->type, AssetType::Prefab);
  EXPECT_EQ(scene.assetRegistry.getByPath("Fire"), nullptr);

  // Positive control: the same type over the same uuid and name with a new body still records a replacement.
  const nlohmann::json prefabOverPrefab = {
    { "assetType", "prefab" },
    { "uuid", uuidString(anotherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };

  const auto prefabCommand = edits::commandForAddAsset(prefabOverPrefab, scene.assetRegistry);
  ASSERT_TRUE(prefabCommand.has_value());
  EXPECT_EQ(*prefabCommand, edits::EditCommand::replaceAsset(anotherUUID(), AssetType::Prefab, "Block", "",
                                                             oldPrefabBody, "Block", "", newPrefabBody));
}

TEST(RecordEdits, AddAssetOverAUUIDHeldUnderAnotherTypeStillRecordsAnInPlaceUpdateByName)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Model,
                                      .path = "models/thing.obj" });
  scene.assetRegistry.registerAsset({ .uuid = anotherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const nlohmann::json prefabNamedBlock = {
    { "assetType", "prefab" },
    { "uuid", uuidString(someOtherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };

  const auto command = edits::commandForAddAsset(prefabNamedBlock, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::replaceAsset(anotherUUID(), AssetType::Prefab, "Block", "",
                                                       oldPrefabBody, "Block", "", newPrefabBody));

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, prefabNamedBlock);

  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID())->body, newPrefabBody);
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->type, AssetType::Model);
}

// "Save as Prefab" mints a fresh uuid every time and the registry keys prefabs by name, so the incoming
// uuid is the one thing about the op that does not survive: the record already under that name is updated
// in place and keeps its own. Recording the incoming uuid would leave a command naming an asset that was
// never registered.
TEST(RecordEdits, AddAssetOverAnExistingPrefabNameReplacesTheRecordThatNameAlreadyHolds)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const nlohmann::json asset = {
    { "assetType", "prefab" },
    { "uuid", uuidString(anotherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };

  const auto command = edits::commandForAddAsset(asset, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::replaceAsset(someOtherUUID(), AssetType::Prefab, "Block", "",
                                                       oldPrefabBody, "Block", "", newPrefabBody));

  // What the registry actually does with that op, which is what the command has to describe.
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, asset);
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  ASSERT_NE(scene.assetRegistry.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, newPrefabBody);
}

TEST(RecordEdits, AddAssetOverAnExistingPathOfAnyOtherTypeIsNotRecorded)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Model,
                                      .path = "models/thing.obj" });

  const nlohmann::json reimport = {
    { "assetType", "model" },
    { "uuid", uuidString(anotherUUID()) },
    { "path", "models/thing.obj" }
  };

  EXPECT_FALSE(edits::commandForAddAsset(reimport, scene.assetRegistry).has_value());

  // registerAsset is first-wins for everything but a prefab body, so that op registers nothing at all -
  // there is no state change to record.
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, reimport);
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);

  // Positive control: the same import at a path nothing holds yet is recorded.
  const nlohmann::json fresh = {
    { "assetType", "model" },
    { "uuid", uuidString(anotherUUID()) },
    { "path", "models/other.obj" }
  };
  EXPECT_TRUE(edits::commandForAddAsset(fresh, scene.assetRegistry).has_value());
}

// --- addAsset's displayName field: carried on the wire, applied to a new record, and left alone by a
// prefab body update in place (see AGENTS.md's note on undo restoring the whole removed record).

TEST(RecordEdits, PackAndUnpackAddAssetRoundTripTheDisplayName)
{
  const nlohmann::json asset = {
    { "assetType", "model" },
    { "uuid", uuidString(someOtherUUID()) },
    { "path", "models/rock.obj" },
    { "displayName", "Rock" }
  };

  const auto unpacked = replication::unpackAddAsset(replication::packAddAsset(asset));
  EXPECT_EQ(unpacked.value("displayName", std::string{}), "Rock");
}

// A message packed before displayName existed carries only the original six strings; unpackAddAsset must
// still parse it (empty displayName) rather than underflow reading a seventh field that was never written.
TEST(RecordEdits, UnpackAddAssetToleratesAMessageWithNoDisplayNameField)
{
  net::Message legacy(net::MessageType::addAsset);
  legacy.writeString("model");
  legacy.writeString(uuidString(someOtherUUID()));
  legacy.writeString("models/rock.obj");
  legacy.writeString("");
  legacy.writeString("");
  legacy.writeString("");

  const auto unpacked = replication::unpackAddAsset(legacy);
  EXPECT_EQ(unpacked.value("displayName", std::string{}), "");
  EXPECT_EQ(unpacked.value("path", std::string{}), "models/rock.obj");

  AssetScene scene;
  SceneManager sceneManager;
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, unpacked);

  const auto* record = scene.assetRegistry.getByUUID(someOtherUUID());
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->path, "models/rock.obj");
  EXPECT_EQ(record->displayName, "");
}

TEST(RecordEdits, ApplyAddAssetWithADisplayNameRegistersTheRecordWithIt)
{
  AssetScene scene;
  SceneManager sceneManager;

  const nlohmann::json asset = {
    { "assetType", "model" },
    { "uuid", uuidString(someOtherUUID()) },
    { "path", "models/rock.obj" },
    { "displayName", "Rock" }
  };

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, asset);

  const auto* record = scene.assetRegistry.getByUUID(someOtherUUID());
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->displayName, "Rock");
}

TEST(RecordEdits, ApplyAddAssetOverAnExistingPrefabNameKeepsTheExistingDisplayName)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });
  scene.assetRegistry.renameAsset(someOtherUUID(), "Old Block");

  const nlohmann::json update = {
    { "assetType", "prefab" },
    { "uuid", uuidString(anotherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, update);

  const auto* record = scene.assetRegistry.getByUUID(someOtherUUID());
  ASSERT_NE(record, nullptr);
  // Positive control: the body did change...
  EXPECT_EQ(record->body, newPrefabBody);
  // ...but the in-place update never touched the existing displayName override.
  EXPECT_EQ(record->displayName, "Old Block");
}

TEST(RecordEdits, RenameAndRemoveAssetCarryTheCurrentRecord)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Script,
                                      .path = "scripts/Player.cs", .className = "PlayerScript" });
  scene.assetRegistry.renameAsset(someOtherUUID(), "Player");

  const auto renamed = edits::commandForRenameAsset(
    replication::buildRenameAsset(someOtherUUID(), "Hero"), scene.assetRegistry);
  ASSERT_TRUE(renamed.has_value());
  EXPECT_EQ(*renamed, edits::EditCommand::renameAsset(someOtherUUID(), "Player", "Hero"));

  const auto removed = edits::commandForRemoveAsset(replication::buildRemoveAsset(someOtherUUID()),
                                                    scene.assetRegistry, sceneManager);
  ASSERT_TRUE(removed.has_value());
  EXPECT_EQ(*removed, edits::EditCommand::removeAsset(someOtherUUID(), AssetType::Script,
                                                      "scripts/Player.cs", "PlayerScript", "", "Player"));

  // An asset the registry does not hold has no before state to read.
  EXPECT_FALSE(edits::commandForRenameAsset(replication::buildRenameAsset(anotherUUID(), "Hero"),
                                            scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForRemoveAsset(replication::buildRemoveAsset(anotherUUID()),
                                            scene.assetRegistry, sceneManager).has_value());
}

// --- replaceAsset through the history: the undo payload re-registers the old record, the redo payload
// the new one, and a body that moved underneath refuses both.

TEST(RecordEdits, ReplaceAssetUndoesToTheOldBodyAndRedoesToTheNewOne)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const nlohmann::json asset = {
    { "assetType", "prefab" },
    { "uuid", uuidString(someOtherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };

  const auto command = edits::commandForAddAsset(asset, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, asset);
  ASSERT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, newPrefabBody);

  edits::EditHistory history;
  history.record(*command);

  const auto undoOutcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(undoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(undoOutcome.messagePayload.has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                             replication::unpackAddAsset(*undoOutcome.messagePayload));
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, oldPrefabBody);

  const auto redoOutcome = history.redo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(redoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(redoOutcome.messagePayload.has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                             replication::unpackAddAsset(*redoOutcome.messagePayload));
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, newPrefabBody);
}

TEST(RecordEdits, ReplaceAssetRefusesToUndoWhenTheBodyMovedUnderneath)
{
  AssetScene scene;
  SceneManager sceneManager;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const nlohmann::json asset = {
    { "assetType", "prefab" },
    { "uuid", uuidString(someOtherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };

  const auto command = edits::commandForAddAsset(asset, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, asset);

  edits::EditHistory history;
  history.record(*command);

  // Someone else saves over the same prefab before the undo runs.
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = R"({"name":"Third"})" });

  const auto outcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  EXPECT_EQ(outcome.result, edits::HistoryResult::targetChanged);
  ASSERT_TRUE(outcome.conflict.has_value());
  EXPECT_EQ(*outcome.conflict, someOtherUUID());
  EXPECT_FALSE(outcome.messagePayload.has_value());
}


// --- Asset-op refusals.

TEST(RecordEdits, AnAddAssetThatCannotBeFaithfullyDescribedIsNotRecorded)
{
  AssetScene scene;

  const nlohmann::json valid = {
    { "assetType", "model" },
    { "uuid", uuidString(someOtherUUID()) },
    { "path", "models/thing.obj" }
  };
  ASSERT_TRUE(edits::commandForAddAsset(valid, scene.assetRegistry).has_value());

  EXPECT_FALSE(edits::commandForAddAsset(nlohmann::json::array(), scene.assetRegistry).has_value());

  auto missingUUID = valid;
  missingUUID.erase("uuid");
  EXPECT_FALSE(edits::commandForAddAsset(missingUUID, scene.assetRegistry).has_value());

  auto malformedUUID = valid;
  malformedUUID["uuid"] = "not-a-uuid";
  EXPECT_FALSE(edits::commandForAddAsset(malformedUUID, scene.assetRegistry).has_value());

  auto numericUUID = valid;
  numericUUID["uuid"] = 12;
  EXPECT_FALSE(edits::commandForAddAsset(numericUUID, scene.assetRegistry).has_value());

  auto unknownType = valid;
  unknownType["assetType"] = "sound";
  EXPECT_FALSE(edits::commandForAddAsset(unknownType, scene.assetRegistry).has_value());

  auto missingType = valid;
  missingType.erase("assetType");
  EXPECT_FALSE(edits::commandForAddAsset(missingType, scene.assetRegistry).has_value());
}

// A prefab named after a path a file asset already holds is not a prefab update, so there is nothing to
// replace and nothing new gets registered.
TEST(RecordEdits, AnAddAssetOfAPrefabOverAFileAssetsPathIsNotRecorded)
{
  AssetScene scene;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Model, .path = "Block" });

  const nlohmann::json prefab = {
    { "assetType", "prefab" },
    { "uuid", uuidString(anotherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };
  EXPECT_FALSE(edits::commandForAddAsset(prefab, scene.assetRegistry).has_value());

  // Positive control: under a name nothing holds, the same prefab is an addition.
  auto fresh = prefab;
  fresh["name"] = "Fresh";
  EXPECT_TRUE(edits::commandForAddAsset(fresh, scene.assetRegistry).has_value());
}

// The registry would never apply a file asset under a prefab's name, so isolating the incoming type from
// the existing record's type is what keeps a replaceAsset of the wrong type off the stack.
TEST(RecordEdits, AnAddAssetOfAFileTypeOverAPrefabsNameIsNotRecorded)
{
  AssetScene scene;

  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const nlohmann::json model = {
    { "assetType", "model" },
    { "uuid", uuidString(anotherUUID()) },
    { "path", "Block" }
  };
  EXPECT_FALSE(edits::commandForAddAsset(model, scene.assetRegistry).has_value());

  // Positive control: a prefab over that same name is a replacement.
  const nlohmann::json prefab = {
    { "assetType", "prefab" },
    { "uuid", uuidString(anotherUUID()) },
    { "name", "Block" },
    { "body", newPrefabBody }
  };
  EXPECT_TRUE(edits::commandForAddAsset(prefab, scene.assetRegistry).has_value());
}

TEST(RecordEdits, RenameAndRemoveAssetRefuseMalformedOps)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Model,
                                      .path = "models/thing.obj" });

  const auto validRename = replication::buildRenameAsset(someOtherUUID(), "Thing");
  const auto validRemove = replication::buildRemoveAsset(someOtherUUID());
  ASSERT_TRUE(edits::commandForRenameAsset(validRename, scene.assetRegistry).has_value());
  ASSERT_TRUE(edits::commandForRemoveAsset(validRemove, scene.assetRegistry, sceneManager).has_value());

  EXPECT_FALSE(edits::commandForRenameAsset(nlohmann::json::array(), scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForRemoveAsset(nlohmann::json::array(), scene.assetRegistry,
                                            sceneManager).has_value());

  auto renameWithoutUUID = validRename;
  renameWithoutUUID.erase("uuid");
  auto removeWithoutUUID = validRemove;
  removeWithoutUUID.erase("uuid");
  EXPECT_FALSE(edits::commandForRenameAsset(renameWithoutUUID, scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForRemoveAsset(removeWithoutUUID, scene.assetRegistry, sceneManager).has_value());

  auto renameWithBadUUID = validRename;
  renameWithBadUUID["uuid"] = "not-a-uuid";
  auto removeWithBadUUID = validRemove;
  removeWithBadUUID["uuid"] = "not-a-uuid";
  EXPECT_FALSE(edits::commandForRenameAsset(renameWithBadUUID, scene.assetRegistry).has_value());
  EXPECT_FALSE(edits::commandForRemoveAsset(removeWithBadUUID, scene.assetRegistry, sceneManager).has_value());
}

TEST(RecordEdits, TerrainAddAndRemoveAreNotRecordedButRenameIs)
{
  AssetScene scene;
  SceneManager sceneManager;
  const auto terrainUUID = someOtherUUID();

  const auto terrainAdd = edits::commandForAddAsset({ { "assetType", "terrain" }, { "uuid", uuidString(terrainUUID) },
                                                      { "path", terrainAssetPath(terrainUUID) } },
                                                    scene.assetRegistry);
  EXPECT_FALSE(terrainAdd.has_value());

  const auto textureUUID = anotherUUID();
  const auto textureAdd = edits::commandForAddAsset({ { "assetType", "texture" }, { "uuid", uuidString(textureUUID) },
                                                      { "path", "textures/a.png" } },
                                                    scene.assetRegistry);
  EXPECT_TRUE(textureAdd.has_value());

  scene.assetRegistry.registerAsset({ .uuid = terrainUUID, .type = AssetType::Terrain,
                                      .path = terrainAssetPath(terrainUUID), .displayName = "Hills" });
  scene.assetRegistry.registerAsset({ .uuid = textureUUID, .type = AssetType::Texture, .path = "textures/a.png" });

  EXPECT_FALSE(edits::commandForRemoveAsset(replication::buildRemoveAsset(terrainUUID), scene.assetRegistry,
                                            sceneManager).has_value());
  EXPECT_TRUE(edits::commandForRemoveAsset(replication::buildRemoveAsset(textureUUID), scene.assetRegistry,
                                           sceneManager).has_value());

  const auto renamed = edits::commandForRenameAsset(replication::buildRenameAsset(terrainUUID, "Dunes"),
                                                    scene.assetRegistry);
  ASSERT_TRUE(renamed.has_value());
  EXPECT_EQ(*renamed, edits::EditCommand::renameAsset(terrainUUID, "Hills", "Dunes"));
}

// --- A same-type op over a held uuid is recorded only when the registry updates that record's body.

namespace {
  struct RecordSnapshot
  {
    bool present = false;
    AssetType type = AssetType::Unknown;
    std::string path;
    std::string body;

    bool operator==(const RecordSnapshot&) const = default;
  };

  RecordSnapshot snapshotOf(const AssetRegistry& registry, const uuids::uuid& uuid)
  {
    const auto* record = registry.getByUUID(uuid);
    return record ? RecordSnapshot{ true, record->type, record->path, record->body } : RecordSnapshot{};
  }

  nlohmann::json prefabOp(const uuids::uuid& uuid, const std::string& name, const std::string& body)
  {
    return { { "assetType", "prefab" }, { "uuid", uuidString(uuid) }, { "name", name }, { "body", body } };
  }
}

TEST(RecordEdits, AddAssetOverItsOwnUUIDAndNameWithANewBodyRecordsAReplaceThatUndoRestores)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const auto op = prefabOp(someOtherUUID(), "Block", newPrefabBody);
  const auto command = edits::commandForAddAsset(op, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::replaceAsset(someOtherUUID(), AssetType::Prefab, "Block", "",
                                                       oldPrefabBody, "Block", "", newPrefabBody));

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, op);
  ASSERT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, newPrefabBody);

  edits::EditHistory history;
  history.record(*command);
  const auto undoOutcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(undoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(undoOutcome.messagePayload.has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                             replication::unpackAddAsset(*undoOutcome.messagePayload));
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->body, oldPrefabBody);
}

TEST(RecordEdits, AddAssetOfASceneOverAnExistingSceneIsNotRecorded)
{
  AssetScene scene;
  SceneManager sceneManager;

  const nlohmann::json sceneOp = { { "assetType", "scene" }, { "uuid", uuidString(someOtherUUID()) },
                                   { "name", "Main" } };
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, sceneOp));
  const auto before = snapshotOf(scene.assetRegistry, someOtherUUID());
  ASSERT_TRUE(before.present);

  EXPECT_FALSE(edits::commandForAddAsset(sceneOp, scene.assetRegistry).has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, sceneOp);
  EXPECT_EQ(snapshotOf(scene.assetRegistry, someOtherUUID()), before);

  // Positive control: a scene under a fresh uuid and name is an addition.
  const nlohmann::json freshScene = { { "assetType", "scene" }, { "uuid", uuidString(anotherUUID()) },
                                      { "name", "Other" } };
  EXPECT_TRUE(edits::commandForAddAsset(freshScene, scene.assetRegistry).has_value());
}

TEST(RecordEdits, AddAssetOfAPrefabOverItsOwnUUIDUnderANewNameIsNotRecorded)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });
  const auto before = snapshotOf(scene.assetRegistry, someOtherUUID());

  const auto renamed = prefabOp(someOtherUUID(), "Brick", newPrefabBody);
  EXPECT_FALSE(edits::commandForAddAsset(renamed, scene.assetRegistry).has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, renamed);
  EXPECT_EQ(snapshotOf(scene.assetRegistry, someOtherUUID()), before);
  EXPECT_EQ(scene.assetRegistry.getByPath("Brick"), nullptr);

  // Positive control: the same op under the record's own name records.
  EXPECT_TRUE(edits::commandForAddAsset(prefabOp(someOtherUUID(), "Block", newPrefabBody),
                                        scene.assetRegistry).has_value());
}

TEST(RecordEdits, AddAssetOfAModelOverItsOwnUUIDAndPathIsNotRecorded)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Model,
                                      .path = "models/thing.obj" });
  const auto before = snapshotOf(scene.assetRegistry, someOtherUUID());

  const nlohmann::json op = { { "assetType", "model" }, { "uuid", uuidString(someOtherUUID()) },
                              { "path", "models/thing.obj" } };
  EXPECT_FALSE(edits::commandForAddAsset(op, scene.assetRegistry).has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, op);
  EXPECT_EQ(snapshotOf(scene.assetRegistry, someOtherUUID()), before);

  // Positive control: a model under a fresh uuid and path is an addition.
  const nlohmann::json fresh = { { "assetType", "model" }, { "uuid", uuidString(anotherUUID()) },
                                 { "path", "models/other.obj" } };
  EXPECT_TRUE(edits::commandForAddAsset(fresh, scene.assetRegistry).has_value());
}

TEST(RecordEdits, AddAssetOfAPrefabOverItsOwnUUIDAndNameWithAnIdenticalBodyIsNotRecorded)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });
  const auto before = snapshotOf(scene.assetRegistry, someOtherUUID());

  const auto same = prefabOp(someOtherUUID(), "Block", oldPrefabBody);
  EXPECT_FALSE(edits::commandForAddAsset(same, scene.assetRegistry).has_value());
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, same);
  EXPECT_EQ(snapshotOf(scene.assetRegistry, someOtherUUID()), before);

  // The same body saved as a prefab over that name under a fresh uuid is the same no-op.
  EXPECT_FALSE(edits::commandForAddAsset(prefabOp(anotherUUID(), "Block", oldPrefabBody),
                                         scene.assetRegistry).has_value());
  EXPECT_TRUE(edits::commandForAddAsset(prefabOp(anotherUUID(), "Block", newPrefabBody),
                                        scene.assetRegistry).has_value());

  // Positive control: a different body records.
  EXPECT_TRUE(edits::commandForAddAsset(prefabOp(someOtherUUID(), "Block", newPrefabBody),
                                        scene.assetRegistry).has_value());
}

TEST(RecordEdits, AddAssetOfAPrefabOverItsOwnUUIDUnderAnotherPrefabsNameReplacesThatPrefab)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });
  scene.assetRegistry.registerAsset({ .uuid = anotherUUID(), .type = AssetType::Prefab,
                                      .path = "Brick", .body = oldPrefabBody });
  const auto ownerBefore = snapshotOf(scene.assetRegistry, someOtherUUID());

  const auto op = prefabOp(someOtherUUID(), "Brick", newPrefabBody);
  const auto command = edits::commandForAddAsset(op, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::replaceAsset(anotherUUID(), AssetType::Prefab, "Brick", "",
                                                       oldPrefabBody, "Brick", "", newPrefabBody));

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, op);
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID())->body, newPrefabBody);
  EXPECT_EQ(snapshotOf(scene.assetRegistry, someOtherUUID()), ownerBefore);
}

// --- A new scene is recorded under the unique name the server registers it as.

namespace {
  nlohmann::json sceneOp(const uuids::uuid& uuid, const std::string& name)
  {
    return { { "assetType", "scene" }, { "uuid", uuidString(uuid) }, { "name", name } };
  }
}

TEST(RecordEdits, AddAssetOfANewSceneUnderATakenNameRecordsTheUniqueNameThatUndoAndRedoCarry)
{
  AssetScene scene;
  SceneManager sceneManager;
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         sceneOp(someOtherUUID(), "Main")));

  const auto op = sceneOp(anotherUUID(), "Main");
  const auto command = edits::commandForAddAsset(op, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::addAsset(anotherUUID(), AssetType::Scene, "Main (2)", "", ""));

  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, op));
  ASSERT_NE(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID())->path, "Main (2)");
  ASSERT_NE(sceneManager.getScene(anotherUUID()), nullptr);
  EXPECT_EQ(sceneManager.getScene(anotherUUID())->getName(), "Main (2)");

  edits::EditHistory history;
  history.record(*command);

  const auto undoOutcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(undoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(undoOutcome.messagePayload.has_value());
  ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, sceneManager,
                                            replication::unpackRemoveAsset(*undoOutcome.messagePayload)));
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(sceneManager.getScene(anotherUUID()), nullptr);
  ASSERT_NE(scene.assetRegistry.getByUUID(someOtherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->path, "Main");
  EXPECT_EQ(sceneManager.getScene(someOtherUUID())->getName(), "Main");

  const auto redoOutcome = history.redo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(redoOutcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(redoOutcome.messagePayload.has_value());
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         replication::unpackAddAsset(*redoOutcome.messagePayload)));
  ASSERT_NE(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID())->path, "Main (2)");
  EXPECT_EQ(sceneManager.getScene(anotherUUID())->getName(), "Main (2)");
}

TEST(RecordEdits, AddAssetOfANewSceneNamedLikeAPrefabRecordsTheUniqueName)
{
  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = someOtherUUID(), .type = AssetType::Prefab,
                                      .path = "Block", .body = oldPrefabBody });

  const auto op = sceneOp(anotherUUID(), "Block");
  const auto command = edits::commandForAddAsset(op, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(*command, edits::EditCommand::addAsset(anotherUUID(), AssetType::Scene, "Block (2)", "", ""));

  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, op));
  ASSERT_NE(scene.assetRegistry.getByUUID(anotherUUID()), nullptr);
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID())->path, "Block (2)");
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->type, AssetType::Prefab);
}

TEST(RecordEdits, AddAssetOfANewSceneUnderAFreeOrEmptyNameRecordsTheNameTheServerRegisters)
{
  AssetScene scene;
  SceneManager sceneManager;

  EXPECT_EQ(edits::commandForAddAsset(sceneOp(anotherUUID(), "Other"), scene.assetRegistry),
            edits::EditCommand::addAsset(anotherUUID(), AssetType::Scene, "Other", "", ""));

  const auto emptyName = sceneOp(anotherUUID(), "");
  EXPECT_EQ(edits::commandForAddAsset(emptyName, scene.assetRegistry),
            edits::EditCommand::addAsset(anotherUUID(), AssetType::Scene, "Scene", "", ""));
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, emptyName));
  EXPECT_EQ(scene.assetRegistry.getByUUID(anotherUUID())->path, "Scene");

  const nlohmann::json unnamed = { { "assetType", "scene" }, { "uuid", uuidString(someOtherUUID()) } };
  EXPECT_EQ(edits::commandForAddAsset(unnamed, scene.assetRegistry),
            edits::EditCommand::addAsset(someOtherUUID(), AssetType::Scene, "New Scene", "", ""));
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, unnamed));
  EXPECT_EQ(scene.assetRegistry.getByUUID(someOtherUUID())->path, "New Scene");
}

TEST(RecordEdits, AddingRenamingAndRemovingAnAudioAssetCanEachBeUndone)
{
  AssetScene scene;
  SceneManager sceneManager;
  edits::EditHistory history;
  const auto uuid = someOtherUUID();
  const nlohmann::json asset = { { "assetType", "audio" }, { "uuid", uuidString(uuid) },
                                 { "path", "assets/audio/jump.wav" } };
  const auto record = [&] { return scene.assetRegistry.getByUUIDOfType(uuid, AssetType::Audio); };
  const auto undo = [&] {
    const auto outcome = history.undo(*scene.objectManager, &scene.assetRegistry);
    EXPECT_TRUE(outcome.messagePayload.has_value());
    return outcome.messagePayload.value();
  };

  const auto added = edits::commandForAddAsset(asset, scene.assetRegistry);
  ASSERT_TRUE(added.has_value());
  history.record(*added);
  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, asset);
  ASSERT_NE(record(), nullptr);

  const auto renameOp = replication::buildRenameAsset(uuid, "Hop");
  const auto renamed = edits::commandForRenameAsset(renameOp, scene.assetRegistry);
  ASSERT_TRUE(renamed.has_value());
  history.record(*renamed);
  replication::applyRenameAsset(scene.assetRegistry, sceneManager, renameOp);
  EXPECT_EQ(record()->displayName, "Hop");

  const auto removeOp = replication::buildRemoveAsset(uuid);
  const auto removed = edits::commandForRemoveAsset(removeOp, scene.assetRegistry, sceneManager);
  ASSERT_TRUE(removed.has_value());
  history.record(*removed);
  replication::applyRemoveAsset(scene.assetRegistry, sceneManager, removeOp);
  ASSERT_EQ(record(), nullptr);

  replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                             replication::unpackAddAsset(undo()));
  ASSERT_NE(record(), nullptr);
  EXPECT_EQ(record()->path, "assets/audio/jump.wav");
  EXPECT_EQ(record()->displayName, "Hop");

  replication::applyRenameAsset(scene.assetRegistry, sceneManager, replication::unpackRenameAsset(undo()));
  EXPECT_EQ(record()->displayName, "");

  replication::applyRemoveAsset(scene.assetRegistry, sceneManager, replication::unpackRemoveAsset(undo()));
  EXPECT_EQ(record(), nullptr);
}
