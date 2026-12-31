#include <gtest/gtest.h>

#include "ProjectAssetChecker.h"
#include "ProjectPacker.h"
#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "TerrainFormatFixtures.h"
#include "TestScene.h"
#include "assets/AssetRecordValidation.h"
#include "assets/AssetRegistry.h"
#include "assets/PhysicsMaterial.h"
#include "edits/AssetWireType.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "objects/Object.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "scenes/SceneManager.h"
#include "terrain/TerrainAddition.h"
#include "terrain/TerrainEdit.h"
#include "terrain/TerrainFormat.h"
#include "terrain/TerrainMaterialRemap.h"
#include "terrain/TerrainPalette.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  using json = nlohmann::json;
  using namespace recordEditsFixtures;

  std::string materialBody(const float friction, const float bounciness)
  {
    return PhysicsMaterial{ friction, bounciness }.serialize().dump();
  }

  AssetRecord materialRecord(const uuids::uuid& uuid, const std::string& name, const std::string& body)
  {
    return { .uuid = uuid, .type = AssetType::PhysicsMaterial, .path = name, .body = body };
  }

  json addBlob(const uuids::uuid& uuid, const std::string& name, const std::string& body)
  {
    return { { "assetType", "physicsMaterial" }, { "uuid", uuidString(uuid) }, { "name", name }, { "body", body } };
  }

  const std::vector<std::string> badBodies = {
    "", "nope", "[]", "{}", R"({"friction":0.5})", R"({"bounciness":0.5})", R"({"friction":-0.1,"bounciness":0})",
    R"({"friction":1,"bounciness":1.5})", R"({"friction":1,"bounciness":-0.5})", R"({"friction":1e39,"bounciness":0})", R"({"friction":1001,"bounciness":0})",
    R"({"friction":"1","bounciness":0})", R"({"friction":null,"bounciness":0})"
  };

  std::vector<std::shared_ptr<Collider>> everyShape()
  {
    return { std::make_shared<BoxCollider>(), std::make_shared<SphereCollider>(), std::make_shared<CapsuleCollider>(),
             std::make_shared<CylinderCollider>(), std::make_shared<ConvexMeshCollider>(),
             std::make_shared<StaticMeshCollider>() };
  }
}

TEST(PhysicsMaterialAsset, ABodyOutOfRangeIsRefusedAndTheEndsOfTheRangeAreNot)
{
  EXPECT_TRUE(isLoadablePhysicsMaterialBody(materialBody(0.0f, 0.0f)));
  EXPECT_TRUE(isLoadablePhysicsMaterialBody(materialBody(1000.0f, 1.0f)));

  for (const auto& body : badBodies)
  {
    EXPECT_FALSE(isLoadablePhysicsMaterialBody(body)) << body;

    AssetRegistry registry;
    registry.registerAsset(materialRecord(someOtherUUID(), "Bad", body));
    EXPECT_EQ(registry.getByPath("Bad"), nullptr) << body;

    const auto reason = refuseAddedAssetReason(addBlob(someOtherUUID(), "Bad", body));
    ASSERT_TRUE(reason.has_value()) << body;
    EXPECT_EQ(*reason, "its body is not a physics material");
  }

  EXPECT_FALSE(refuseAddedAssetReason(addBlob(someOtherUUID(), "Ice", materialBody(0.02f, 0.0f))).has_value());
}

TEST(PhysicsMaterialAsset, SavingTheNameAgainUpdatesTheBodyAndABadOneDoesNot)
{
  AssetRegistry registry;
  registry.registerAsset(materialRecord(someOtherUUID(), "Ice", materialBody(0.02f, 0.0f)));
  PhysicsMaterialTable table;
  table.refresh(registry);
  ASSERT_NE(table.find(someOtherUUID()), nullptr);

  registry.registerAsset(materialRecord(anotherUUID(), "Ice", materialBody(0.5f, 0.25f)));
  table.refresh(registry);
  EXPECT_EQ(registry.getByUUID(anotherUUID()), nullptr);
  ASSERT_NE(table.find(someOtherUUID()), nullptr);
  EXPECT_EQ(*table.find(someOtherUUID()), (PhysicsMaterial{ 0.5f, 0.25f }));

  registry.registerAsset(materialRecord(anotherUUID(), "Ice", "garbage"));
  EXPECT_EQ(registry.getByUUID(someOtherUUID())->body, materialBody(0.5f, 0.25f));

  registry.removeAsset(someOtherUUID());
  table.refresh(registry);
  EXPECT_EQ(table.find(someOtherUUID()), nullptr);
}

TEST(PhysicsMaterialAsset, ATableFollowsARegistryMovedOverTheOneItRead)
{
  AssetRegistry registry;
  registry.registerAsset(materialRecord(someOtherUUID(), "Ice", materialBody(0.02f, 0.0f)));
  PhysicsMaterialTable table;
  table.refresh(registry);

  // As a project load does: as many changes as the one it replaces.
  AssetRegistry loaded;
  loaded.registerAsset(materialRecord(someOtherUUID(), "Ice", materialBody(0.9f, 0.0f)));
  registry = std::move(loaded);
  table.refresh(registry);

  ASSERT_NE(table.find(someOtherUUID()), nullptr);
  EXPECT_EQ(table.find(someOtherUUID())->friction, 0.9f);
}

TEST(PhysicsMaterialAsset, AProjectAndASnapshotCarryItAndAnOlderProjectLoads)
{
  AssetRegistry registry;
  registry.registerAsset(materialRecord(someOtherUUID(), "Ice", materialBody(0.02f, 0.5f)));
  registry.renameAsset(someOtherUUID(), "Black ice");

  const auto saved = registry.serialize();
  ASSERT_EQ(saved.at("physicsMaterials").size(), 1u);
  EXPECT_EQ(saved.at("physicsMaterials").at(0).at("body").at("bounciness"), 0.5f);

  AssetRegistry fromFile;
  fromFile.loadFromJSON(saved);
  net::Message message(net::MessageType::snapshot);
  registry.pack(message);
  AssetRegistry fromWire;
  net::MessageReader reader(message);
  fromWire.unpack(reader);

  for (const auto* copy : { &fromFile, &fromWire })
  {
    const auto* record = copy->getByUUIDOfType(someOtherUUID(), AssetType::PhysicsMaterial);
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->path, "Ice");
    EXPECT_EQ(record->displayName, "Black ice");
    EXPECT_EQ(json::parse(record->body), json::parse(materialBody(0.02f, 0.5f)));
  }

  AssetRegistry older;
  older.loadFromJSON({ { "particleEffects", json::array() } });
  EXPECT_TRUE(older.getAssets().empty());
}

TEST(PhysicsMaterialAsset, AddingReplacingAndRemovingUndoAndRedo)
{
  AssetScene scene;
  SceneManager sceneManager;
  edits::EditHistory history;

  const auto apply = [&](const json& blob) {
    const auto command = edits::commandForAddAsset(blob, scene.assetRegistry);
    ASSERT_TRUE(command.has_value());
    ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry, blob));
    history.record(*command);
  };
  const auto step = [&](const bool undo) {
    const auto outcome = undo ? history.undo(*scene.objectManager, &scene.assetRegistry)
                              : history.redo(*scene.objectManager, &scene.assetRegistry);
    ASSERT_EQ(outcome.result, edits::HistoryResult::applied);
    ASSERT_TRUE(outcome.messagePayload.has_value());
    if (outcome.messagePayload->getType() == net::MessageType::removeAsset)
    {
      ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, sceneManager,
                                                replication::unpackRemoveAsset(*outcome.messagePayload)));
    }
    else
    {
      ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                             replication::unpackAddAsset(*outcome.messagePayload)));
    }
  };
  const auto body = [&] {
    const auto* record = scene.assetRegistry.getByUUID(someOtherUUID());
    return record ? record->body : std::string{ "gone" };
  };

  apply(addBlob(someOtherUUID(), "Ice", materialBody(0.02f, 0.0f)));
  apply(addBlob(anotherUUID(), "Ice", materialBody(0.4f, 0.0f)));
  EXPECT_EQ(body(), materialBody(0.4f, 0.0f));

  const auto removal = replication::buildRemoveAsset(someOtherUUID());
  const auto command = edits::commandForRemoveAsset(removal, scene.assetRegistry, sceneManager);
  ASSERT_TRUE(command.has_value());
  ASSERT_TRUE(replication::applyRemoveAsset(scene.assetRegistry, sceneManager, removal));
  history.record(*command);

  step(true);
  EXPECT_EQ(body(), materialBody(0.4f, 0.0f));
  step(true);
  EXPECT_EQ(body(), materialBody(0.02f, 0.0f));
  step(true);
  EXPECT_EQ(body(), "gone");
  step(false);
  EXPECT_EQ(body(), materialBody(0.02f, 0.0f));
}

TEST(PhysicsMaterialAsset, ItSharesTheNameSpaceAndTravelsUnderItsWireString)
{
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::PhysicsMaterial), "physicsMaterial");
  EXPECT_EQ(edits::assetTypeFromWireString("physicsMaterial"), AssetType::PhysicsMaterial);

  AssetScene scene;
  SceneManager sceneManager;
  scene.assetRegistry.registerAsset({ .uuid = anotherUUID(), .type = AssetType::Prefab, .path = "Block",
                                      .body = oldPrefabBody });
  EXPECT_FALSE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                          addBlob(someOtherUUID(), "Block", materialBody(1.0f, 0.0f))));
  EXPECT_TRUE(replication::applyAddAsset(scene.assetRegistry, sceneManager, scene.componentRegistry,
                                         addBlob(someOtherUUID(), "Rubber", materialBody(1.0f, 0.8f))));
}

TEST(PhysicsMaterialAsset, TheProjectCheckerAcceptsAGoodRecordAndNamesABadBody)
{
  const fixtures::Scene scene;
  const auto check = [&](const json& body) {
    const json assets = { { "physicsMaterials", json::array({ { { "name", "Ice" },
      { "uuid", uuidString(someOtherUUID()) }, { "body", body } } }) } };

    return ProjectAssetChecker(scene.componentRegistry, false).check(assets);
  };

  EXPECT_TRUE(check(json::parse(materialBody(0.02f, 0.0f))).empty());
  EXPECT_FALSE(check({ { "friction", -1.0f }, { "bounciness", 0.0f } }).empty());
}

TEST(PhysicsMaterialAsset, EveryColliderShapeSavesAndSendsItsMaterial)
{
  const auto sources = everyShape();
  const auto fromFile = everyShape();
  const auto fromWire = everyShape();

  for (size_t i = 0; i < sources.size(); ++i)
  {
    SCOPED_TRACE(i);
    const auto owner = std::make_shared<Object>("Owner");
    owner->addComponent(sources[i]);
    EXPECT_TRUE(sources[i]->getMaterial().is_nil());
    EXPECT_EQ(sources[i]->serialize().at("material"), "");
    sources[i]->setMaterial(someOtherUUID());

    const auto fileOwner = std::make_shared<Object>("File");
    fileOwner->addComponent(fromFile[i]);
    fromFile[i]->loadFromJSON(sources[i]->serialize());
    EXPECT_EQ(fromFile[i]->getMaterial(), someOtherUUID());

    // A file from before materials, and a value that is no uuid, both mean none.
    auto older = sources[i]->serialize();
    older.erase("material");
    fromFile[i]->loadFromJSON(older);
    EXPECT_TRUE(fromFile[i]->getMaterial().is_nil());
    older["material"] = 7;
    fromFile[i]->loadFromJSON(older);
    EXPECT_TRUE(fromFile[i]->getMaterial().is_nil());

    net::Message message(net::MessageType::snapshot);
    sources[i]->pack(message);
    const auto wireOwner = std::make_shared<Object>("Wire");
    wireOwner->addComponent(fromWire[i]);
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    fromWire[i]->unpack(reader);
    EXPECT_EQ(fromWire[i]->getMaterial(), someOtherUUID());
    EXPECT_EQ(reader.remaining(), 0u);
  }
}

TEST(PhysicsMaterialAsset, ATerrainColliderTakesNone)
{
  Terrain terrain;
  terrain.setMaterial(someOtherUUID());

  EXPECT_TRUE(terrain.getMaterial().is_nil());
}

TEST(PhysicsMaterialAsset, APaletteEntryKeepsItsMaterialThroughEveryEncoding)
{
  auto description = terrainFormatFixtures::makeDescription();
  const auto plainHash = terrain::paletteHash(description.palette);

  // Old descriptions and terrain files have no such key.
  const auto plain = terrain::addTerrainAssetJson(description);
  EXPECT_EQ(plain.at("body").get<std::string>().find("physicsMaterial"), std::string::npos);

  description.palette[1].physicsMaterial = someOtherUUID();
  EXPECT_NE(terrain::paletteHash(description.palette), plainHash);

  const auto added = terrain::parseAddedTerrain(terrain::addTerrainAssetJson(description));
  ASSERT_TRUE(added.has_value());
  EXPECT_EQ(added->palette, description.palette);
  const auto addedPlain = terrain::parseAddedTerrain(plain);
  ASSERT_TRUE(addedPlain.has_value());
  EXPECT_TRUE(addedPlain->palette[1].physicsMaterial.is_nil());

  terrain::TerrainIndex index;
  index.description = description;
  const auto text = terrain::writeIndex(index);
  ASSERT_TRUE(text.has_value());
  terrain::TerrainIndex read;
  std::string error;
  ASSERT_TRUE(terrain::parseIndex({ reinterpret_cast<const uint8_t*>(text->data()), text->size() }, description.uuid,
                                  read, error)) << error;
  EXPECT_EQ(read.description.palette, description.palette);

  const auto remap = terrain::remapForMove(2, 0, 1);
  ASSERT_TRUE(remap.has_value());
  const auto edit = terrain::unpackTerrainEdit(
    terrain::packRemapEdit(description.uuid, 1, *remap, plainHash, description.palette, {}));
  ASSERT_TRUE(edit.has_value());
  EXPECT_EQ(edit->palette, description.palette);
}

TEST(PhysicsMaterialAsset, ASnapshotCarriesPaletteMaterials)
{
  const fixtures::Scene scene;
  AssetRegistry assets;
  SceneManager scenes;
  terrain::TerrainStore store;
  auto description = terrainFormatFixtures::makeDescription();
  description.palette[0].physicsMaterial = someOtherUUID();
  assets.registerAsset({ .uuid = description.uuid, .type = AssetType::Terrain,
                         .path = terrainAssetPath(description.uuid) });
  ASSERT_NE(store.create(description), nullptr);

  net::Message message(net::MessageType::snapshot);
  ProjectPacker(&assets, &scenes, scene.componentRegistry, &store).pack(message);

  AssetRegistry viewAssets;
  SceneManager viewScenes;
  terrain::TerrainStore viewStore;
  ProjectPacker(&viewAssets, &viewScenes, scene.componentRegistry, &viewStore).unpack(message);

  ASSERT_NE(viewStore.description(description.uuid), nullptr);
  EXPECT_EQ(viewStore.description(description.uuid)->palette, description.palette);
}
