#include <gtest/gtest.h>

#include "assets/AssetRegistry.h"
#include "edits/AssetWireType.h"
#include "Replication.h"
#include "TestScene.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>

namespace {
  uuids::uuid uuidFrom(const std::string& text)
  {
    return uuids::uuid::from_string(text).value();
  }

  const auto modelUUID = uuidFrom("11111111-1111-1111-1111-111111111111");
  const auto otherUUID = uuidFrom("22222222-2222-2222-2222-222222222222");
  const auto prefabUUID = uuidFrom("33333333-3333-3333-3333-333333333333");
  const auto missingUUID = uuidFrom("99999999-9999-9999-9999-999999999999");

  AssetRecord model(const uuids::uuid& uuid, const std::string& path)
  {
    return { .uuid = uuid, .type = AssetType::Model, .path = path };
  }

  AssetRecord texture(const uuids::uuid& uuid, const std::string& path)
  {
    return { .uuid = uuid, .type = AssetType::Texture, .path = path };
  }

  std::string prefabBody(const std::string& name)
  {
    const nlohmann::json body = {
      { "name", name },
      { "uuid", "44444444-4444-4444-4444-444444444444" },
      { "children", nlohmann::json::array() },
      { "components", nlohmann::json::array() },
      { "scripts", nlohmann::json::array() }
    };

    return body.dump();
  }
}

TEST(AssetRegistry, LooksARecordUpByUuidAndByPath)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));

  const auto* byUUID = registry.getByUUID(modelUUID);
  ASSERT_NE(byUUID, nullptr);
  EXPECT_EQ(byUUID->path, "assets/models/cube.glb");

  EXPECT_EQ(registry.getByPath("assets/models/cube.glb"), byUUID);

  EXPECT_EQ(registry.getByUUID(missingUUID), nullptr);
  EXPECT_EQ(registry.getByPath("assets/models/nothing.glb"), nullptr);
}

TEST(AssetRegistry, GetByUUIDOfTypeRejectsAnUnknownOrWrongTypedUUID)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));
  registry.registerAsset(texture(otherUUID, "assets/textures/brick.png"));

  // Positive control: the right uuid with the right type is returned.
  const auto* asModel = registry.getByUUIDOfType(modelUUID, AssetType::Model);
  ASSERT_NE(asModel, nullptr);
  EXPECT_EQ(asModel->path, "assets/models/cube.glb");

  // A texture uuid asked for as a Model must fail safely rather than hand back the wrong record.
  EXPECT_EQ(registry.getByUUIDOfType(otherUUID, AssetType::Model), nullptr);

  // An unregistered uuid fails the same way regardless of the requested type.
  EXPECT_EQ(registry.getByUUIDOfType(missingUUID, AssetType::Model), nullptr);
}

TEST(AssetRegistry, RegisteringAPathTwiceKeepsTheFirstRecord)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));
  registry.registerAsset(model(otherUUID, "assets/models/cube.glb"));

  // First-wins: importing the same file again must not mint a second uuid, or every reference to the
  // original would be pointing at a record nothing else knows about.
  EXPECT_NE(registry.getByUUID(modelUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(otherUUID), nullptr);
  EXPECT_EQ(registry.getAssets().size(), 1u);
}

TEST(AssetRegistry, ReRegisteringAPrefabUpdatesItsBodyInPlace)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });
  registry.registerAsset({ .uuid = otherUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block v2") });

  // "Save as Prefab" over an existing name means update it, and the uuid has to survive or every
  // instance in the scene loses its asset.
  ASSERT_EQ(registry.getAssets().size(), 1u);
  ASSERT_NE(registry.getByUUID(prefabUUID), nullptr);
  EXPECT_EQ(registry.getPrefabBody(prefabUUID).at("name"), "Block v2");
}

TEST(AssetRegistry, GivesNoPrefabBodyForAnythingElse)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Model, .path = "assets/models/cube.glb",
                           .body = prefabBody("Not A Prefab") });
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });

  // Positive control: a registered prefab does have a body.
  EXPECT_EQ(registry.getPrefabBody(prefabUUID).at("name"), "Block");

  // Callers skip on a null body rather than throwing in the middle of a tick. The model record holds a
  // valid object body, so only its type keeps getPrefabBody from returning it.
  EXPECT_TRUE(registry.getPrefabBody(missingUUID).is_null());
  EXPECT_TRUE(registry.getPrefabBody(modelUUID).is_null());
}

TEST(AssetRegistry, RenamingChangesOnlyTheDisplayName)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));

  registry.renameAsset(modelUUID, "Nicer Cube");

  const auto* record = registry.getByUUID(modelUUID);
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->displayName, "Nicer Cube");

  // The path is the registry key and the file on disk, so a rename must leave it alone.
  EXPECT_EQ(record->path, "assets/models/cube.glb");
  EXPECT_EQ(registry.getByPath("assets/models/cube.glb"), record);
}

TEST(AssetRegistry, RenamingAnUnknownUuidDoesNothing)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));

  registry.renameAsset(missingUUID, "Nothing");

  EXPECT_EQ(registry.getAssets().size(), 1u);
  EXPECT_TRUE(registry.getByUUID(modelUUID)->displayName.empty());
}

TEST(AssetRegistry, RemovingFreesThePathForReuse)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));

  registry.removeAsset(modelUUID);

  EXPECT_EQ(registry.getByUUID(modelUUID), nullptr);
  EXPECT_EQ(registry.getByPath("assets/models/cube.glb"), nullptr);

  // The path key has to go with the record, or a name-keyed prefab could never be recreated.
  registry.registerAsset(model(otherUUID, "assets/models/cube.glb"));

  EXPECT_NE(registry.getByUUID(otherUUID), nullptr);
}

TEST(AssetRegistry, ARepeatedUuidUnderANewPathLeavesNoPathKeyBehindAfterRemoval)
{
  const auto thirdUUID = uuidFrom("44444444-4444-4444-4444-444444444444");

  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "x.glb"));
  registry.registerAsset(model(modelUUID, "y.glb"));

  registry.removeAsset(modelUUID);

  // The second path was never the record's, so it must not have been reserved for it.
  registry.registerAsset(model(otherUUID, "y.glb"));

  ASSERT_NE(registry.getByUUID(otherUUID), nullptr);
  ASSERT_NE(registry.getByPath("y.glb"), nullptr);
  EXPECT_EQ(registry.getByPath("y.glb")->uuid, otherUUID);

  // Positive control: a never-used path registers as before.
  registry.registerAsset(model(thirdUUID, "z.glb"));
  EXPECT_NE(registry.getByUUID(thirdUUID), nullptr);
}

TEST(AssetRegistry, ARepeatedUuidUnderANewPathChangesNothing)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "x.glb"));
  const auto version = registry.getVersion();

  registry.registerAsset(model(modelUUID, "y.glb"));

  EXPECT_EQ(registry.getByPath("y.glb"), nullptr);
  ASSERT_NE(registry.getByPath("x.glb"), nullptr);
  EXPECT_EQ(registry.getByPath("x.glb")->uuid, modelUUID);
  EXPECT_EQ(registry.getByUUID(modelUUID)->path, "x.glb");
  EXPECT_EQ(registry.getAssets().size(), 1u);
  EXPECT_EQ(registry.getVersion(), version);
}

TEST(AssetRegistry, RemovingAnUnknownUuidDoesNothing)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));

  registry.removeAsset(missingUUID);

  EXPECT_EQ(registry.getAssets().size(), 1u);
}

TEST(AssetRegistry, BumpsItsVersionWhenTheContentsChange)
{
  AssetRegistry registry;
  const auto initial = registry.getVersion();

  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));
  const auto afterRegister = registry.getVersion();
  EXPECT_GT(afterRegister, initial);

  registry.renameAsset(modelUUID, "Nicer Cube");
  const auto afterRename = registry.getVersion();
  EXPECT_GT(afterRename, afterRegister);

  registry.removeAsset(modelUUID);
  const auto afterRemove = registry.getVersion();
  EXPECT_GT(afterRemove, afterRename);

  registry.clear();
  EXPECT_GT(registry.getVersion(), afterRemove);
}

TEST(AssetRegistry, BumpsItsVersionWhenAPrefabBodyScriptPathOrScriptKindChanges)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });

  const auto beforePrefabUpdate = registry.getVersion();
  registry.registerAsset({ .uuid = otherUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block v2") });
  const auto afterPrefabUpdate = registry.getVersion();
  EXPECT_GT(afterPrefabUpdate, beforePrefabUpdate);
  EXPECT_EQ(registry.getPrefabBody(prefabUUID).at("name"), "Block v2");

  registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Script, .className = "PlayerScript" });
  const auto afterCompiledScript = registry.getVersion();
  registry.registerAsset({ .uuid = missingUUID, .type = AssetType::Script,
                           .path = "scripts/Player.cs", .className = "PlayerScript" });
  const auto afterPathFillIn = registry.getVersion();
  EXPECT_GT(afterPathFillIn, afterCompiledScript);
  ASSERT_NE(registry.getByUUID(modelUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(modelUUID)->path, "scripts/Player.cs");

  EXPECT_TRUE(registry.setScriptKind(modelUUID, ScriptKind::Object));
  const auto afterKindChange = registry.getVersion();
  EXPECT_GT(afterKindChange, afterPathFillIn);

  EXPECT_FALSE(registry.setScriptKind(modelUUID, ScriptKind::Object));
  EXPECT_EQ(registry.getVersion(), afterKindChange);
}

TEST(AssetRegistry, ClearDropsEverything)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });

  registry.clear();

  EXPECT_TRUE(registry.getAssets().empty());
  EXPECT_EQ(registry.getByPath("assets/models/cube.glb"), nullptr);
}

TEST(AssetRegistry, RoundTripsEveryRecordKindThroughBothPaths)
{
  AssetRegistry original;
  original.registerAsset(model(modelUUID, "assets/models/cube.glb"));
  original.registerAsset({ .uuid = otherUUID, .type = AssetType::Script,
                           .path = "scripts/UserScripts/Player.cs", .className = "PlayerScript" });
  original.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });
  original.registerAsset(texture(missingUUID, "assets/textures/brick.png"));
  original.renameAsset(modelUUID, "Nicer Cube");
  original.renameAsset(otherUUID, "Nicer Script");
  original.renameAsset(prefabUUID, "Nicer Block");

  AssetRegistry fromJson;
  fromJson.loadFromJSON(original.serialize());

  net::Message message(net::MessageType::snapshot);
  original.pack(message);

  net::MessageReader reader(message);
  AssetRegistry fromWire;
  fromWire.unpack(reader);

  for (const auto* registry : { &fromJson, &fromWire })
  {
    ASSERT_EQ(registry->getAssets().size(), 4u);

    const auto* rebuiltModel = registry->getByUUID(modelUUID);
    ASSERT_NE(rebuiltModel, nullptr);
    EXPECT_EQ(rebuiltModel->path, "assets/models/cube.glb");
    EXPECT_EQ(rebuiltModel->displayName, "Nicer Cube");

    const auto* rebuiltScript = registry->getByUUID(otherUUID);
    ASSERT_NE(rebuiltScript, nullptr);
    EXPECT_EQ(rebuiltScript->className, "PlayerScript");
    EXPECT_EQ(rebuiltScript->path, "scripts/UserScripts/Player.cs");
    EXPECT_EQ(rebuiltScript->displayName, "Nicer Script");

    const auto* rebuiltTexture = registry->getByUUID(missingUUID);
    ASSERT_NE(rebuiltTexture, nullptr);
    EXPECT_EQ(rebuiltTexture->type, AssetType::Texture);
    EXPECT_EQ(rebuiltTexture->path, "assets/textures/brick.png");

    const auto* rebuiltPrefab = registry->getByUUID(prefabUUID);
    ASSERT_NE(rebuiltPrefab, nullptr);
    EXPECT_EQ(rebuiltPrefab->displayName, "Nicer Block");
    EXPECT_EQ(registry->getPrefabBody(prefabUUID).at("name"), "Block");
  }
}

TEST(AssetRegistry, LoadingMergesIntoWhateverIsAlreadyThere)
{
  AssetRegistry source;
  source.registerAsset(model(modelUUID, "assets/models/cube.glb"));

  AssetRegistry target;
  target.registerAsset(model(otherUUID, "assets/models/sphere.glb"));
  target.loadFromJSON(source.serialize());

  // Neither loadFromJSON nor unpack clears first. Loading a project replaces rather than merges only
  // because its callers parse into a fresh registry and swap that in - a precondition this type neither
  // states nor enforces, so pin the behavior it actually has.
  EXPECT_EQ(target.getAssets().size(), 2u);
  EXPECT_NE(target.getByUUID(otherUUID), nullptr);
}

TEST(AssetRegistry, RefusesAPrefabWithAnEmptyBody)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block", .body = "" });

  EXPECT_EQ(registry.getAssets().size(), 0u);
  EXPECT_EQ(registry.getByPath("Block"), nullptr);
}

TEST(AssetRegistry, RefusesAPrefabWhoseBodyIsNotAnObject)
{
  AssetRegistry registry;

  // A number, a bare string and malformed text are all "parses, but not an object" or "does not parse" -
  // every one of them must be refused rather than registered as a prefab that can never instantiate.
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Number", .body = "5" });
  registry.registerAsset({ .uuid = otherUUID, .type = AssetType::Prefab, .path = "Str", .body = "\"hi\"" });
  registry.registerAsset({ .uuid = missingUUID, .type = AssetType::Prefab, .path = "Broken", .body = "{ not json" });

  EXPECT_EQ(registry.getAssets().size(), 0u);
}

TEST(AssetRegistry, RegistersAPrefabWithAValidObjectBody)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });

  // Positive control: a real object body is the case every refusal above is measured against.
  ASSERT_NE(registry.getByUUID(prefabUUID), nullptr);
  EXPECT_EQ(registry.getPrefabBody(prefabUUID).at("name"), "Block");
}

TEST(AssetRegistry, ACorruptPrefabUpdateLeavesTheOriginalBodyAndUuidInPlace)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });

  // Re-registering under the same name normally updates the body in place; a corrupt update must not be
  // allowed to clobber a good body just because the name already exists.
  registry.registerAsset({ .uuid = otherUUID, .type = AssetType::Prefab, .path = "Block", .body = "" });
  registry.registerAsset({ .uuid = otherUUID, .type = AssetType::Prefab, .path = "Block", .body = "5" });

  ASSERT_NE(registry.getByUUID(prefabUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(otherUUID), nullptr);
  EXPECT_EQ(registry.getPrefabBody(prefabUUID).at("name"), "Block");
}

TEST(AssetRegistry, ANonPrefabRecordWithAnEmptyBodyIsStillRegistered)
{
  AssetRegistry registry;
  registry.registerAsset(model(modelUUID, "assets/models/cube.glb"));

  // Every non-prefab type carries an empty body by design (see AssetRecord::body) - the prefab body check
  // must not reach into them.
  ASSERT_NE(registry.getByUUID(modelUUID), nullptr);
  EXPECT_TRUE(registry.getByUUID(modelUUID)->body.empty());
}

TEST(AssetRegistry, AProjectWithAValidPrefabRoundTripsThroughBothPaths)
{
  AssetRegistry original;
  original.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Block",
                           .body = prefabBody("Block") });

  AssetRegistry fromJson;
  fromJson.loadFromJSON(original.serialize());

  net::Message message(net::MessageType::snapshot);
  original.pack(message);

  net::MessageReader reader(message);
  AssetRegistry fromWire;
  fromWire.unpack(reader);

  for (const auto* registry : { &fromJson, &fromWire })
  {
    ASSERT_EQ(registry->getAssets().size(), 1u);
    ASSERT_NE(registry->getByUUID(prefabUUID), nullptr);
    EXPECT_EQ(registry->getPrefabBody(prefabUUID).at("name"), "Block");
  }
}

TEST(AssetRegistry, ApplyAddAssetRegistersATextureWithItsPathAndDisplayName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  const nlohmann::json asset = { { "assetType", "texture" }, { "uuid", uuids::to_string(otherUUID) },
                                 { "path", "assets/textures/brick.png" }, { "displayName", "Brick" } };
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset);

  const auto* record = registry.getByUUID(otherUUID);
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->type, AssetType::Texture);
  EXPECT_EQ(record->path, "assets/textures/brick.png");
  EXPECT_EQ(record->displayName, "Brick");
  EXPECT_EQ(registry.getByUUIDOfType(otherUUID, AssetType::Model), nullptr);
}

TEST(AssetRegistry, ApplyAddAssetRegistersAScriptWithItsClassName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  const nlohmann::json asset = { { "assetType", "script" }, { "uuid", uuids::to_string(otherUUID) },
                                 { "path", "scripts/Spinner.cs" }, { "className", "Spinner" } };
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset);

  const auto* record = registry.getByUUID(otherUUID);
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->type, AssetType::Script);
  EXPECT_EQ(record->path, "scripts/Spinner.cs");
  EXPECT_EQ(record->className, "Spinner");
  EXPECT_TRUE(record->displayName.empty());
}

TEST(AssetRegistry, ApplyAddAssetCreatesASceneAndRegistersItUnderItsName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  const nlohmann::json asset = { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                                 { "name", "Level One" } };
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset);

  const auto created = sceneManager.getScene(otherUUID);
  ASSERT_NE(created, nullptr);
  EXPECT_EQ(created->getName(), "Level One");

  const auto* record = registry.getByUUID(otherUUID);
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->type, AssetType::Scene);
  EXPECT_EQ(record->path, "Level One");
}

TEST(AssetRegistry, ApplyAddAssetGivesASecondSceneOfTheSameNameADistinctOne)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  const nlohmann::json first = { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) } };
  const nlohmann::json second = { { "assetType", "scene" }, { "uuid", uuids::to_string(modelUUID) } };
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, first);
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, second);

  const auto firstScene = sceneManager.getScene(otherUUID);
  const auto secondScene = sceneManager.getScene(modelUUID);
  ASSERT_NE(firstScene, nullptr);
  ASSERT_NE(secondScene, nullptr);
  EXPECT_EQ(firstScene->getName(), "New Scene");
  EXPECT_EQ(secondScene->getName(), "New Scene (2)");

  ASSERT_NE(registry.getByUUID(modelUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(modelUUID)->path, "New Scene (2)");
}

TEST(AssetRegistry, ApplyAddAssetRenamesASceneThatCollidesWithAPrefabName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Cylinder",
                           .body = prefabBody("Cylinder") });
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                             { { "assetType", "scene" }, { "uuid", uuids::to_string(modelUUID) },
                               { "name", "Main" } });
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                                           { "name", "Cylinder" } }));

  const auto created = sceneManager.getScene(otherUUID);
  ASSERT_NE(created, nullptr);
  EXPECT_EQ(created->getName(), "Cylinder (2)");

  const auto* record = registry.getByUUID(otherUUID);
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->type, AssetType::Scene);
  EXPECT_EQ(record->path, "Cylinder (2)");

  const auto* prefab = registry.getByPath("Cylinder");
  ASSERT_NE(prefab, nullptr);
  EXPECT_EQ(prefab->uuid, prefabUUID);
  EXPECT_EQ(prefab->type, AssetType::Prefab);

  EXPECT_TRUE(replication::applyRenameAsset(registry, sceneManager,
                                            replication::buildRenameAsset(otherUUID, "Arena")));
  EXPECT_EQ(sceneManager.getScene(otherUUID)->getName(), "Arena");

  replication::applyRemoveAsset(registry, sceneManager, replication::buildRemoveAsset(otherUUID));
  EXPECT_EQ(sceneManager.getScene(otherUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(otherUUID), nullptr);
  EXPECT_NE(registry.getByUUID(prefabUUID), nullptr);
}

TEST(AssetRegistry, ApplyAddAssetRefusesAPrefabUnderAScenesName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                                           { "name", "Main" } }));

  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "prefab" }, { "uuid", uuids::to_string(prefabUUID) },
                                            { "name", "Main" }, { "body", prefabBody("Main") } }));

  EXPECT_EQ(registry.getByUUID(prefabUUID), nullptr);
  const auto* owner = registry.getByPath("Main");
  ASSERT_NE(owner, nullptr);
  EXPECT_EQ(owner->uuid, otherUUID);
  EXPECT_EQ(owner->type, AssetType::Scene);
  EXPECT_NE(sceneManager.getScene(otherUUID), nullptr);

  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "prefab" }, { "uuid", uuids::to_string(prefabUUID) },
                                           { "name", "Fresh" }, { "body", prefabBody("Fresh") } }));
  ASSERT_NE(registry.getByUUID(prefabUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(prefabUUID)->path, "Fresh");
}

TEST(AssetRegistry, ApplyAddAssetUpdatesAPrefabOfTheSameName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Cylinder",
                           .body = prefabBody("Cylinder") });

  const std::string updated = prefabBody("Updated");
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "prefab" }, { "uuid", uuids::to_string(otherUUID) },
                                           { "name", "Cylinder" }, { "body", updated } }));

  EXPECT_EQ(registry.getByUUID(otherUUID), nullptr);
  const auto* record = registry.getByPath("Cylinder");
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->uuid, prefabUUID);
  EXPECT_EQ(record->body, updated);
}

TEST(AssetRegistry, ApplyAddAssetRefusesAModelAndATextureWhosePathIsAScenesName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                                           { "name", "Main" } }));

  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "model" }, { "uuid", uuids::to_string(modelUUID) },
                                            { "path", "Main" } }));
  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "texture" }, { "uuid", uuids::to_string(prefabUUID) },
                                            { "path", "Main" } }));
  EXPECT_EQ(registry.getByUUID(modelUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(prefabUUID), nullptr);
  EXPECT_EQ(registry.getByPath("Main")->type, AssetType::Scene);

  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "model" }, { "uuid", uuids::to_string(modelUUID) },
                                           { "path", "other.glb" } }));
  EXPECT_NE(registry.getByUUID(modelUUID), nullptr);
}

TEST(AssetRegistry, ApplyAddAssetTreatsReimportingASameTypeFileAssetAsSuccess)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  const nlohmann::json asset = { { "assetType", "model" }, { "uuid", uuids::to_string(modelUUID) },
                                 { "path", "x.glb" } };
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset));
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset));
  EXPECT_EQ(registry.getAssets().size(), 1u);
}

TEST(AssetRegistry, ApplyAddAssetRefusesAPrefabWithAnUnusableBody)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  for (const std::string body : { std::string{ "garbage" }, std::string{} })
  {
    EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                            { { "assetType", "prefab" }, { "uuid", uuids::to_string(prefabUUID) },
                                              { "name", "Block" }, { "body", body } }));
    EXPECT_EQ(registry.getByUUID(prefabUUID), nullptr);
    EXPECT_EQ(registry.getByPath("Block"), nullptr);
  }

  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "prefab" }, { "uuid", uuids::to_string(prefabUUID) },
                                           { "name", "Block" }, { "body", prefabBody("Block") } }));
  EXPECT_NE(registry.getByUUID(prefabUUID), nullptr);
}

TEST(AssetRegistry, ApplyAddAssetRefusesAScriptWhosePathIsAScenesName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                                           { "name", "Main" } }));

  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "script" }, { "uuid", uuids::to_string(modelUUID) },
                                            { "path", "Main" }, { "className", "Spinner" } }));
  EXPECT_EQ(registry.getByUUID(modelUUID), nullptr);

  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "script" }, { "uuid", uuids::to_string(modelUUID) },
                                           { "path", "scripts/Spinner.cs" }, { "className", "Spinner" } }));
  EXPECT_NE(registry.getByUUID(modelUUID), nullptr);
}

TEST(AssetRegistry, ApplyAddAssetAcceptsAModelWithANewUuidAtAnExistingModelPath)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "model" }, { "uuid", uuids::to_string(modelUUID) },
                                           { "path", "x.glb" } }));
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "model" }, { "uuid", uuids::to_string(otherUUID) },
                                           { "path", "x.glb" } }));
  EXPECT_EQ(registry.getByPath("x.glb")->uuid, modelUUID);
}

TEST(AssetRegistry, ApplyAddAssetKeepsAFreeSceneNameNextToAPrefab)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  registry.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Cylinder",
                           .body = prefabBody("Cylinder") });
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                             { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                               { "name", "Arena" } });

  ASSERT_NE(sceneManager.getScene(otherUUID), nullptr);
  EXPECT_EQ(sceneManager.getScene(otherUUID)->getName(), "Arena");
  ASSERT_NE(registry.getByUUID(otherUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(otherUUID)->path, "Arena");
}

TEST(AssetRegistry, ApplyAddAssetIgnoresAMalformedUuidAndAnUnknownType)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "texture" }, { "uuid", "not-a-uuid" },
                                            { "path", "a.png" } }));
  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "hologram" }, { "uuid", uuids::to_string(otherUUID) } }));
  EXPECT_TRUE(registry.getAssets().empty());

  // Positive control: the same shape with a known type registers.
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                             { { "assetType", "texture" }, { "uuid", uuids::to_string(otherUUID) },
                               { "path", "a.png" } });
  EXPECT_EQ(registry.getAssets().size(), 1u);
}

TEST(AssetRegistry, ApplyAddAssetKeepsOnlyTheFirstPathOfARepeatedUuid)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                             { { "assetType", "model" }, { "uuid", uuids::to_string(modelUUID) },
                               { "path", "x.glb" } });
  replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                             { { "assetType", "model" }, { "uuid", uuids::to_string(modelUUID) },
                               { "path", "y.glb" } });

  EXPECT_EQ(registry.getByPath("y.glb"), nullptr);
  ASSERT_NE(registry.getByPath("x.glb"), nullptr);
  EXPECT_EQ(registry.getByPath("x.glb")->uuid, modelUUID);
  EXPECT_EQ(registry.getAssets().size(), 1u);
}

TEST(AssetRegistry, TerrainRecordRoundTripsThroughJsonAndTheWire)
{
  AssetRegistry registry;
  const AssetRecord terrain = { .uuid = modelUUID, .type = AssetType::Terrain, .path = terrainAssetPath(modelUUID),
                                .displayName = "Hills" };
  registry.registerAsset(terrain);
  ASSERT_NE(registry.getByUUID(modelUUID), nullptr);

  const auto checkCopy = [&](const AssetRegistry& copy) {
    const auto* record = copy.getByUUID(modelUUID);
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->type, AssetType::Terrain);
    EXPECT_EQ(record->path, terrain.path);
    EXPECT_EQ(record->displayName, "Hills");
    EXPECT_EQ(copy.getAssets().size(), 1u);
  };

  const auto json = registry.serialize();
  ASSERT_EQ(json.at("terrains").size(), 1u);
  AssetRegistry fromJson;
  fromJson.loadFromJSON(json);
  checkCopy(fromJson);

  net::Message message(net::MessageType::snapshot);
  registry.pack(message);
  net::MessageReader reader(message);
  AssetRegistry fromWire;
  fromWire.unpack(reader);
  checkCopy(fromWire);
}

TEST(AssetRegistry, TerrainRecordWithANonCanonicalPathIsRefused)
{
  AssetRegistry registry;

  const std::string otherPath = terrainAssetPath(otherUUID);
  for (const std::string& path : { std::string("terrain/../x"), otherPath, std::string() })
  {
    registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Terrain, .path = path });
    EXPECT_EQ(registry.getByUUID(modelUUID), nullptr) << path;
  }

  registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Terrain, .path = terrainAssetPath(modelUUID),
                           .className = "X" });
  registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Terrain, .path = terrainAssetPath(modelUUID),
                           .body = "{}" });
  EXPECT_EQ(registry.getByUUID(modelUUID), nullptr);

  registry.registerAsset({ .uuid = uuids::uuid{}, .type = AssetType::Terrain,
                           .path = terrainAssetPath(uuids::uuid{}) });
  EXPECT_TRUE(registry.getAssets().empty());

  const auto letteredUUID = uuidFrom("abcdefab-cdef-abcd-efab-cdefabcdefab");
  auto upperPath = terrainAssetPath(letteredUUID);
  std::transform(upperPath.begin() + 8, upperPath.end(), upperPath.begin() + 8,
                 [](const unsigned char c) { return std::toupper(c); });
  ASSERT_NE(upperPath, terrainAssetPath(letteredUUID));
  registry.registerAsset({ .uuid = letteredUUID, .type = AssetType::Terrain, .path = upperPath });
  EXPECT_EQ(registry.getByUUID(letteredUUID), nullptr);
  registry.registerAsset({ .uuid = letteredUUID, .type = AssetType::Terrain, .path = terrainAssetPath(letteredUUID) });
  EXPECT_NE(registry.getByUUID(letteredUUID), nullptr);

  registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Terrain, .path = terrainAssetPath(modelUUID) });
  EXPECT_NE(registry.getByUUID(modelUUID), nullptr);
}

TEST(AssetRegistry, HostileTerrainEntriesAreRefusedOnJsonLoadAndWireUnpack)
{
  const auto entry = [](const std::string& path) {
    return nlohmann::json{ { "filePath", path }, { "uuid", uuids::to_string(modelUUID) } };
  };
  const auto loadJson = [&](const std::string& path) {
    AssetRegistry registry;
    registry.loadFromJSON({ { "terrains", nlohmann::json::array({ entry(path) }) } });

    return registry.getByUUID(modelUUID) != nullptr;
  };
  const auto unpackWire = [](const std::string& path) {
    net::Message message(net::MessageType::snapshot);
    message.write(static_cast<uint32_t>(1));
    message.write(AssetType::Terrain);
    message.writeString(uuids::to_string(modelUUID));
    message.writeString(path);
    message.writeString("");
    message.writeString("");
    message.writeString("");
    message.write(ScriptKind::Either);
    message.write(false);
    message.writeString(""); // skeleton

    net::MessageReader reader(message);
    AssetRegistry registry;
    registry.unpack(reader);

    return registry.getByUUID(modelUUID) != nullptr;
  };

  EXPECT_TRUE(loadJson(terrainAssetPath(modelUUID)));
  EXPECT_TRUE(unpackWire(terrainAssetPath(modelUUID)));

  EXPECT_FALSE(loadJson("terrain/../x"));
  EXPECT_FALSE(unpackWire("terrain/../x"));
  EXPECT_FALSE(loadJson("C:/evil/x"));
  EXPECT_FALSE(unpackWire("C:/evil/x"));
}

TEST(AssetRegistry, TerrainWireTypeMapsBothWays)
{
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Terrain), "terrain");
  EXPECT_EQ(edits::assetTypeFromWireString("terrain"), AssetType::Terrain);
  EXPECT_EQ(edits::assetTypeFromWireString(edits::assetTypeToWireString(AssetType::Model)), AssetType::Model);
}

TEST(AssetRegistry, ApplyAddAssetRegistersATerrainOnlyUnderItsCanonicalPath)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "terrain" }, { "uuid", uuids::to_string(modelUUID) },
                                            { "path", "terrain/../x" } }));
  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "terrain" }, { "uuid", uuids::to_string(modelUUID) },
                                            { "path", terrainAssetPath(otherUUID) } }));
  EXPECT_TRUE(registry.getAssets().empty());

  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "terrain" }, { "uuid", uuids::to_string(modelUUID) },
                                           { "path", terrainAssetPath(modelUUID) } }));
  const auto* record = registry.getByUUID(modelUUID);
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->type, AssetType::Terrain);
}

TEST(AssetRegistry, AnAudioRecordRoundTripsThroughJsonAndTheWire)
{
  AssetRegistry original;
  original.registerAsset({ .uuid = otherUUID, .type = AssetType::Audio, .path = "assets/audio/jump.wav",
                           .displayName = "Jump" });

  const auto json = original.serialize();
  ASSERT_EQ(json.at("audio").size(), 1u);
  EXPECT_EQ(json.at("audio").at(0).at("filePath"), "assets/audio/jump.wav");
  AssetRegistry fromJson;
  fromJson.loadFromJSON(json);

  net::Message message(net::MessageType::snapshot);
  original.pack(message);
  net::MessageReader reader(message);
  AssetRegistry fromWire;
  fromWire.unpack(reader);

  for (const auto* registry : { &fromJson, &fromWire })
  {
    const auto* record = registry->getByUUIDOfType(otherUUID, AssetType::Audio);
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->path, "assets/audio/jump.wav");
    EXPECT_EQ(record->displayName, "Jump");
  }
}

TEST(AssetRegistry, AProjectWithoutAnAudioArrayLoads)
{
  AssetRegistry source;
  source.registerAsset(texture(otherUUID, "assets/textures/brick.png"));
  auto json = source.serialize();
  json.erase("audio");

  AssetRegistry loaded;
  loaded.loadFromJSON(json);

  EXPECT_NE(loaded.getByUUID(otherUUID), nullptr);
  EXPECT_EQ(loaded.getAssets().size(), 1u);
}

TEST(AssetRegistry, ApplyAddAssetTakesAnAudioPathOnlyWhenItStaysInTheProject)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;
  const auto add = [&](const std::string& path) {
    const nlohmann::json asset = { { "assetType", "audio" }, { "uuid", uuids::to_string(otherUUID) },
                                   { "path", path } };
    replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset);
    return registry.getByUUIDOfType(otherUUID, AssetType::Audio);
  };

  for (const std::string path : { "", "C:\\sounds\\jump.wav", "/sounds/jump.wav", "../jump.wav" })
  {
    EXPECT_EQ(add(path), nullptr) << path;
  }

  const auto* record = add("assets/audio/jump.wav");
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->path, "assets/audio/jump.wav");
}
