#include <gtest/gtest.h>

#include "TerrainAssetUndoFixtures.h"
#include "TerrainPaletteEditor.h"
#include "Replication.h"
#include "assets/AssetRegistry.h"
#include "edits/EditCommand.h"
#include "edits/RecordTerrainEdits.h"
#include "edits/TerrainSetChunks.h"
#include "edits/TerrainRestore.h"
#include "terrain/TerrainAddition.h"
#include "terrain/TerrainChunk.h"
#include "terrain/TerrainEdit.h"
#include "terrain/TerrainEditApply.h"
#include "terrain/TerrainMaterialRemap.h"
#include "terrain/TerrainPalette.h"
#include "terrain/TerrainStore.h"
#include "terrain/TerrainVolume.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cctype>
#include <cmath>
#include <limits>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

using namespace terrainAssetUndoFixtures;

namespace {
  const auto albedoId = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();
  const auto specularId = uuids::uuid::from_string("33333333-3333-4333-8333-333333333333").value();

  std::vector<terrain::TerrainMaterial> paletteOf(const size_t count)
  {
    std::vector<terrain::TerrainMaterial> palette;

    for (size_t i = 0; i < count; ++i)
    {
      palette.push_back({ "m" + std::to_string(i), albedoId, specularId });
    }

    return palette;
  }

  std::bitset<256> usedIndices(const std::initializer_list<size_t> indices)
  {
    std::bitset<256> used;

    for (const size_t index : indices)
    {
      used.set(index);
    }

    return used;
  }

  terrain::TerrainDescription descriptionWith(const uuids::uuid& uuid, std::vector<terrain::TerrainMaterial> palette,
                                              const float voxelSize = 1.0f)
  {
    terrain::TerrainDescription description;
    description.uuid = uuid;
    description.voxelSize = voxelSize;
    description.palette = std::move(palette);

    return description;
  }

  // Solid samples carry first, and solidSecond at index 1; the last sample is air carrying airMaterial.
  std::shared_ptr<const terrain::TerrainChunk> denseWithMaterials(const uint8_t first, const uint8_t solidSecond,
                                                                  const uint8_t airMaterial)
  {
    std::vector<int16_t> distances(terrain::samplesPerChunk, -1);
    std::vector<uint8_t> materials(terrain::samplesPerChunk, first);
    materials[1] = solidSecond;
    distances.back() = terrain::airDistance;
    materials.back() = airMaterial;

    return terrain::TerrainChunk::dense(std::move(distances), std::move(materials));
  }

  bool applyReplacement(Side& side, const nlohmann::json& asset, const bool expectUpload = false)
  {
    return replication::applyAddAssetWithTerrain(side.assets, side.scenes, side.components, side.store, asset,
                                                 expectUpload);
  }

  // A created terrain on an editor side and a server side, with helpers to set the palette on both.
  struct Pair
  {
    World world;

    Pair()
    {
      world.create();
      EXPECT_TRUE(world.serverHolds());
    }

    void setPalette(std::vector<terrain::TerrainMaterial> palette)
    {
      auto description = *world.editor.store.description(terrainId);
      description.palette = std::move(palette);
      ASSERT_TRUE(world.editor.store.applyDescription(description));
      ASSERT_TRUE(world.server.store.applyDescription(description));
    }

    [[nodiscard]] const std::vector<terrain::TerrainMaterial>& serverPalette() const
    {
      return world.server.store.description(terrainId)->palette;
    }
  };
}

TEST(TerrainPalette, ThePaletteHoldsAtMostSixteenMaterialsEverywhere)
{
  EXPECT_EQ(terrain::maxPaletteSize, 16u);

  EXPECT_TRUE(terrain::isValidDescription(descriptionWith(terrainId, paletteOf(16))));
  EXPECT_FALSE(terrain::isValidDescription(descriptionWith(terrainId, paletteOf(17))));

  EXPECT_TRUE(terrain::parseAddedTerrain(terrain::addTerrainAssetJson(descriptionWith(terrainId, paletteOf(16)))));
  EXPECT_FALSE(terrain::parseAddedTerrain(terrain::addTerrainAssetJson(descriptionWith(terrainId, paletteOf(17)))));
}

TEST(TerrainPalette, MaterialsInUseReadsDenseAndUniformChunks)
{
  terrain::TerrainVolume volume(1.0f);
  EXPECT_TRUE(terrain::materialsInUse(volume).none());

  volume.setChunk({ 0, 0, 0 }, denseWithMaterials(3, 7, 9));
  volume.setChunk({ 1, 0, 0 }, solid(5));

  const auto used = terrain::materialsInUse(volume);
  EXPECT_EQ(used, usedIndices({ 3, 5, 7 }));
  EXPECT_FALSE(used.test(9));
  EXPECT_FALSE(used.test(0));

  // A uniform air chunk carries a material that nothing shows.
  volume.setChunk({ 2, 0, 0 }, terrain::TerrainChunk::uniform(terrain::airDistance, 4));
  EXPECT_FALSE(terrain::materialsInUse(volume).test(4));
}

TEST(TerrainPalette, AddMaterialAppendsAndRefusesAPastTheLimitAndALongName)
{
  auto palette = paletteOf(15);

  EXPECT_FALSE(terrain::addMaterial(palette, { "sand", albedoId, {} }).has_value());
  ASSERT_EQ(palette.size(), 16u);
  EXPECT_EQ(palette.back().name, "sand");

  EXPECT_TRUE(terrain::addMaterial(palette, { "one too many", {}, {} }).has_value());
  EXPECT_EQ(palette.size(), 16u);

  auto shortPalette = paletteOf(1);
  EXPECT_TRUE(terrain::addMaterial(shortPalette, { std::string(terrain::maxMaterialNameLength + 1, 'a'), {}, {} })
                .has_value());
  EXPECT_EQ(shortPalette.size(), 1u);
  EXPECT_FALSE(terrain::addMaterial(shortPalette, { std::string(terrain::maxMaterialNameLength, 'a'), {}, {} })
                 .has_value());
}

TEST(TerrainPalette, RemoveMaterialRefusesAnyIndexAtOrBelowAPaintedOne)
{
  auto palette = paletteOf(4);

  const auto usedEntry = terrain::removeMaterial(palette, 2, usedIndices({ 2 }));
  ASSERT_TRUE(usedEntry.has_value());
  EXPECT_EQ(*usedEntry, "Material 2 is painted on the terrain");

  const auto beforeUsed = terrain::removeMaterial(palette, 1, usedIndices({ 3 }));
  ASSERT_TRUE(beforeUsed.has_value());
  EXPECT_EQ(*beforeUsed, "Material 3 is painted on the terrain");

  EXPECT_TRUE(terrain::removeMaterial(palette, 4, {}).has_value());
  EXPECT_EQ(palette, paletteOf(4));

  EXPECT_FALSE(terrain::removeMaterial(palette, 3, usedIndices({ 0, 1, 2 })).has_value());
  EXPECT_EQ(palette, paletteOf(3));

  EXPECT_FALSE(terrain::removeMaterial(palette, 0, {}).has_value());
  ASSERT_EQ(palette.size(), 2u);
  EXPECT_EQ(palette[0].name, "m1");
}

TEST(TerrainPalette, EraseMaterialRemovesAPaintedEntryThatRemoveMaterialRefuses)
{
  auto refused = paletteOf(3);
  EXPECT_TRUE(terrain::removeMaterial(refused, 1, usedIndices({ 1 })).has_value());
  EXPECT_EQ(refused, paletteOf(3));

  auto erased = paletteOf(3);
  EXPECT_FALSE(terrain::eraseMaterial(erased, 1).has_value());
  ASSERT_EQ(erased.size(), 2u);
  EXPECT_EQ(erased[0].name, "m0");
  EXPECT_EQ(erased[1].name, "m2");

  EXPECT_TRUE(terrain::eraseMaterial(erased, 2).has_value());
  EXPECT_EQ(erased.size(), 2u);
}

TEST(TerrainPalette, RenameMoveAndTextureEditsApplyAndRefuseBadInput)
{
  auto palette = paletteOf(3);

  EXPECT_FALSE(terrain::renameMaterial(palette, 1, "rock").has_value());
  EXPECT_EQ(palette[1].name, "rock");
  EXPECT_TRUE(terrain::renameMaterial(palette, 3, "x").has_value());
  EXPECT_TRUE(terrain::renameMaterial(palette, 1, std::string(terrain::maxMaterialNameLength + 1, 'a')).has_value());
  EXPECT_EQ(palette[1].name, "rock");

  EXPECT_FALSE(terrain::moveMaterial(palette, 0, 2).has_value());
  EXPECT_EQ(palette[0].name, "rock");
  EXPECT_EQ(palette[1].name, "m2");
  EXPECT_EQ(palette[2].name, "m0");

  EXPECT_FALSE(terrain::moveMaterial(palette, 2, 0).has_value());
  EXPECT_EQ(palette[0].name, "m0");
  EXPECT_EQ(palette[1].name, "rock");
  EXPECT_EQ(palette[2].name, "m2");

  const auto unchanged = palette;
  EXPECT_FALSE(terrain::moveMaterial(palette, 1, 1).has_value());
  EXPECT_EQ(palette, unchanged);
  EXPECT_TRUE(terrain::moveMaterial(palette, 3, 0).has_value());
  EXPECT_TRUE(terrain::moveMaterial(palette, 0, 3).has_value());
  EXPECT_EQ(palette, unchanged);

  EXPECT_FALSE(terrain::setMaterialTextures(palette, 2, specularId, albedoId).has_value());
  EXPECT_EQ(palette[2].albedoTexture, specularId);
  EXPECT_EQ(palette[2].specularTexture, albedoId);
  EXPECT_TRUE(terrain::setMaterialTextures(palette, 3, {}, {}).has_value());
}

TEST(TerrainPaletteReplacement, ABodyOverAHeldTerrainReplacesOnlyThePalette)
{
  Pair pair;
  auto& server = pair.world.server;

  const auto volume = server.store.find(terrainId);
  const auto chunksBefore = volume->snapshotChunks();
  const auto before = *server.store.description(terrainId);
  ASSERT_EQ(before.palette.size(), 0u);

  auto replaced = before;
  replaced.palette = paletteOf(2);
  replaced.chunkCount = 99;

  std::optional<terrain::TerrainDescription> created;
  EXPECT_TRUE(replication::applyAddAssetWithTerrain(server.assets, server.scenes, server.components, server.store,
                                                    terrain::paletteReplacementAssetJson(
                                                      replaced, terrain::paletteHash(before.palette)),
                                                    true, &created));

  EXPECT_FALSE(created.has_value());
  EXPECT_EQ(server.store.description(terrainId)->palette, paletteOf(2));
  EXPECT_EQ(server.store.description(terrainId)->chunkCount, before.chunkCount);
  EXPECT_FLOAT_EQ(server.store.description(terrainId)->voxelSize, before.voxelSize);
  EXPECT_EQ(server.store.find(terrainId), volume);
  EXPECT_EQ(volume->snapshotChunks(), chunksBefore);
  EXPECT_FALSE(server.store.expectedChunks(terrainId).has_value());
  EXPECT_NE(server.assets.getByUUIDOfType(terrainId, AssetType::Terrain), nullptr);
}

TEST(TerrainPaletteReplacement, AResentCreateBodyOverAHeldTerrainReplacesOnlyThePalette)
{
  Pair pair;
  auto& server = pair.world.server;
  const auto volume = server.store.find(terrainId);
  const auto chunksBefore = volume->snapshotChunks();
  ASSERT_FALSE(chunksBefore.empty());

  auto resent = *server.store.description(terrainId);
  resent.palette = paletteOf(2);
  auto asset = terrain::paletteReplacementAssetJson(
    resent, terrain::paletteHash(server.store.description(terrainId)->palette));
  asset["displayName"] = "Again";

  std::optional<terrain::TerrainDescription> created;
  EXPECT_TRUE(replication::applyAddAssetWithTerrain(server.assets, server.scenes, server.components, server.store,
                                                    asset, true, &created));

  EXPECT_FALSE(created.has_value());
  EXPECT_EQ(server.store.description(terrainId)->palette, paletteOf(2));
  EXPECT_EQ(server.store.find(terrainId), volume);
  EXPECT_EQ(volume->snapshotChunks(), chunksBefore);
  EXPECT_FALSE(server.store.expectedChunks(terrainId).has_value());
}

TEST(TerrainPaletteReplacement, ARestoreOverAHeldTerrainIsRefusedAndTakesNeitherChunksNorPalette)
{
  Pair pair;
  auto& editor = pair.world.editor;
  pair.setPalette(paletteOf(1));

  const auto volume = editor.store.find(terrainId);
  const auto chunksBefore = volume->snapshotChunks();

  auto description = *editor.store.description(terrainId);
  description.palette = paletteOf(3);
  terrain::TerrainVolume::ChunkMap chunks;
  chunks[{ 0, 0, 0 }] = noise(77);
  const auto restore = edits::makeTerrainRestore(description, chunks, "Hills");

  EXPECT_EQ(edits::applyTerrainRestore(editor.assets, editor.scenes, editor.components, editor.store, restore),
            nullptr);
  EXPECT_EQ(volume->snapshotChunks(), chunksBefore);
  EXPECT_EQ(editor.store.description(terrainId)->palette, paletteOf(1));

  // Control: once the terrain is gone the same restore applies.
  editor.store.remove(terrainId);
  editor.assets.removeAsset(terrainId);
  EXPECT_NE(edits::applyTerrainRestore(editor.assets, editor.scenes, editor.components, editor.store, restore),
            nullptr);
  EXPECT_EQ(editor.store.description(terrainId)->palette, paletteOf(3));
}

TEST(TerrainPaletteReplacement, AChangedVoxelSizeOrAnInvalidPaletteIsRefusedWithNothingChanged)
{
  Pair pair;
  auto& server = pair.world.server;
  pair.setPalette(paletteOf(1));

  const auto held = *server.store.description(terrainId);
  const auto heldHash = terrain::paletteHash(held.palette);

  auto control = held;
  control.palette = paletteOf(3);
  EXPECT_TRUE(applyReplacement(server, terrain::paletteReplacementAssetJson(control, heldHash)));
  EXPECT_EQ(server.store.description(terrainId)->palette.size(), 3u);
  pair.setPalette(paletteOf(1));

  auto otherVoxels = held;
  otherVoxels.voxelSize = 2.0f;
  otherVoxels.palette = paletteOf(3);
  EXPECT_FALSE(applyReplacement(server, terrain::paletteReplacementAssetJson(otherVoxels, heldHash)));

  auto oversized = held;
  oversized.palette = paletteOf(17);
  EXPECT_FALSE(applyReplacement(server, terrain::paletteReplacementAssetJson(oversized, heldHash)));

  EXPECT_EQ(*server.store.description(terrainId), held);
  EXPECT_EQ(server.store.find(terrainId)->chunks().size(), static_cast<size_t>(createdChunks));
}

TEST(TerrainPaletteReplacement, OtherCasesKeepTheirRefusalAndTheCreatePathStillCreates)
{
  const auto otherId = uuids::uuid::from_string("dddddddd-dddd-4ddd-8ddd-dddddddddddd").value();
  const auto components = std::make_shared<ComponentRegistry>();

  Side side;
  side.components = components;
  EXPECT_TRUE(applyReplacement(side, terrain::addTerrainAssetJson(descriptionWith(otherId, paletteOf(1))), true));
  ASSERT_NE(side.store.find(otherId), nullptr);

  // The store holds a terrain the registry does not know: refused.
  Side orphan;
  orphan.components = components;
  ASSERT_NE(orphan.store.create(descriptionWith(otherId, {})), nullptr);
  EXPECT_FALSE(applyReplacement(orphan, terrain::addTerrainAssetJson(descriptionWith(otherId, paletteOf(1)))));
  EXPECT_TRUE(orphan.store.description(otherId)->palette.empty());

  // The registry holds the uuid as another type.
  Side other;
  other.components = components;
  other.assets.registerAsset({ .uuid = otherId, .type = AssetType::Model, .path = "models/a.obj" });
  EXPECT_FALSE(applyReplacement(other, terrain::addTerrainAssetJson(descriptionWith(otherId, paletteOf(1)))));
  EXPECT_EQ(other.store.find(otherId), nullptr);
}

TEST(TerrainPaletteCommand, IsNothingForAnUnknownTerrainAnInvalidOrUnchangedPalette)
{
  Pair pair;
  const auto& store = pair.world.editor.store;

  EXPECT_FALSE(edits::commandForTerrainPalette(terrainId, store, {}).has_value());
  EXPECT_FALSE(edits::commandForTerrainPalette(terrainId, store, paletteOf(17)).has_value());

  const terrain::TerrainStore empty;
  EXPECT_FALSE(edits::commandForTerrainPalette(terrainId, empty, paletteOf(1)).has_value());

  EXPECT_TRUE(edits::commandForTerrainPalette(terrainId, store, paletteOf(1)).has_value());
}

// Models an editor that applies the undo and redo payload to its own registry and store before the server
// gets it.
TEST(TerrainPaletteCommand, UndoAndRedoCarryThePaletteThroughTheWireWhenTheEditorAppliesThePayloadLocally)
{
  Pair pair;
  auto& world = pair.world;
  const auto beforePalette = paletteOf(1);
  pair.setPalette(beforePalette);

  const auto command = edits::commandForTerrainPalette(terrainId, world.editor.store, paletteOf(3));
  ASSERT_TRUE(command.has_value());
  world.history.record(*command);

  auto description = *world.editor.store.description(terrainId);
  description.palette = paletteOf(3);
  const auto asset = terrain::paletteReplacementAssetJson(description, terrain::paletteHash(beforePalette));
  ASSERT_TRUE(applyReplacement(world.editor, asset));
  world.sendAddAsset(replication::packAddAsset(asset));
  EXPECT_EQ(pair.serverPalette(), paletteOf(3));

  const auto undone = world.undo();
  ASSERT_TRUE(undone.ok());
  ASSERT_TRUE(undone.messagePayload.has_value());
  EXPECT_FALSE(undone.terrainRestore.has_value());

  const auto undoAsset = replication::unpackAddAsset(*undone.messagePayload);
  ASSERT_TRUE(terrain::parseAddedTerrain(undoAsset).has_value());

  ASSERT_TRUE(applyReplacement(world.editor, undoAsset));
  world.sendAddAsset(*undone.messagePayload);
  EXPECT_EQ(pair.serverPalette(), beforePalette);
  EXPECT_EQ(world.editor.store.description(terrainId)->palette, beforePalette);

  const auto redone = world.redo();
  ASSERT_TRUE(redone.ok());
  ASSERT_TRUE(redone.messagePayload.has_value());
  ASSERT_TRUE(applyReplacement(world.editor, replication::unpackAddAsset(*redone.messagePayload)));
  world.sendAddAsset(*redone.messagePayload);
  EXPECT_EQ(pair.serverPalette(), paletteOf(3));
}

TEST(TerrainPaletteCommand, UndoAndRedoAreRefusedWhenTheLivePaletteDiffers)
{
  Pair pair;
  auto& world = pair.world;
  pair.setPalette(paletteOf(1));

  const auto command = edits::commandForTerrainPalette(terrainId, world.editor.store, paletteOf(3));
  ASSERT_TRUE(command.has_value());
  world.history.record(*command);

  auto description = *world.editor.store.description(terrainId);
  description.palette = paletteOf(3);
  ASSERT_TRUE(world.editor.store.applyDescription(description));

  // The live palette is the command's after palette: undo is accepted and redo is not (controls).
  EXPECT_TRUE(command->validateForUndo(*world.scene.objectManager, &world.editor.assets, nullptr,
                                       &world.editor.store).ok());
  EXPECT_FALSE(command->validateForRedo(*world.scene.objectManager, &world.editor.assets, nullptr,
                                        &world.editor.store).ok());

  description.palette = paletteOf(2);
  ASSERT_TRUE(world.editor.store.applyDescription(description));

  const auto changed = command->validateForUndo(*world.scene.objectManager, &world.editor.assets, nullptr,
                                                &world.editor.store);
  EXPECT_EQ(changed.failure, edits::ValidationFailure::targetChanged);

  const auto noStore = command->validateForUndo(*world.scene.objectManager, &world.editor.assets);
  EXPECT_EQ(noStore.failure, edits::ValidationFailure::targetMissing);

  EXPECT_EQ(world.undo().result, edits::HistoryResult::targetChanged);
}

TEST(TerrainPalette, MaterialColorIsValidatedAndSetOnAnExistingEntry)
{
  auto palette = paletteOf(2);
  EXPECT_EQ(palette[0].color, glm::vec3(1.0f));

  EXPECT_FALSE(terrain::setMaterialColor(palette, 1, glm::vec3(0.0f, 0.5f, 1.0f)).has_value());
  EXPECT_EQ(palette[1].color, glm::vec3(0.0f, 0.5f, 1.0f));
  EXPECT_EQ(palette[0].color, glm::vec3(1.0f));

  const auto before = palette;
  EXPECT_TRUE(terrain::setMaterialColor(palette, 2, glm::vec3(0.5f)).has_value());
  EXPECT_TRUE(terrain::setMaterialColor(palette, 0, glm::vec3(1.5f, 0.0f, 0.0f)).has_value());
  EXPECT_TRUE(terrain::setMaterialColor(palette, 0, glm::vec3(0.0f, -0.1f, 0.0f)).has_value());
  EXPECT_TRUE(terrain::setMaterialColor(palette, 0, glm::vec3(0.0f, 0.0f, std::nanf(""))).has_value());
  EXPECT_EQ(palette, before);

  EXPECT_FALSE(terrain::addMaterial(palette, { "tint", {}, {}, glm::vec3(0.3f, 0.2f, 0.1f) }).has_value());
  EXPECT_EQ(palette.back().color, glm::vec3(0.3f, 0.2f, 0.1f));
}

TEST(TerrainPalette, AnInvalidColorMakesTheDescriptionAndTheBodyInvalid)
{
  for (const float bad : { 1.5f, -0.1f, std::numeric_limits<float>::quiet_NaN(),
                           std::numeric_limits<float>::infinity() })
  {
    auto palette = paletteOf(1);
    palette[0].color.b = bad;
    EXPECT_FALSE(terrain::isValidDescription(descriptionWith(terrainId, palette)));
  }

  EXPECT_TRUE(terrain::isValidDescription(descriptionWith(terrainId, paletteOf(1))));

  auto asset = terrain::addTerrainAssetJson(descriptionWith(terrainId, paletteOf(1)));
  for (const auto& bad : { nlohmann::json("red"), nlohmann::json::array({ 1, 2 }), nlohmann::json::array({ 1, 2, "x" }),
                           nlohmann::json::array({ 1.5, 0, 0 }), nlohmann::json::array({ 0, -0.1, 0 }) })
  {
    auto body = nlohmann::json::parse(asset["body"].get<std::string>());
    body["palette"][0]["color"] = bad;
    auto edited = asset;
    edited["body"] = body.dump();
    EXPECT_FALSE(terrain::parseAddedTerrain(edited).has_value()) << bad;
  }
}

TEST(TerrainPalette, ABodyRoundTripsTheColorAndAMissingColorReadsAsWhite)
{
  auto palette = paletteOf(2);
  palette[1].color = glm::vec3(0.25f, 0.5f, 0.125f);

  auto asset = terrain::addTerrainAssetJson(descriptionWith(terrainId, palette));
  const auto parsed = terrain::parseAddedTerrain(asset);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->palette, palette);

  auto body = nlohmann::json::parse(asset["body"].get<std::string>());
  for (auto& entry : body["palette"])
  {
    entry.erase("color");
  }
  asset["body"] = body.dump();

  const auto older = terrain::parseAddedTerrain(asset);
  ASSERT_TRUE(older.has_value());
  EXPECT_EQ(older->palette[0].color, glm::vec3(1.0f));
  EXPECT_EQ(older->palette[1].color, glm::vec3(1.0f));
}

TEST(TerrainPaletteReplacement, AColorEditReplacesAndUndoRestoresThePreviousColor)
{
  Pair pair;
  auto& world = pair.world;
  auto first = paletteOf(2);
  first[0].color = glm::vec3(0.1f, 0.2f, 0.3f);
  pair.setPalette(first);

  auto second = first;
  ASSERT_FALSE(terrain::setMaterialColor(second, 0, glm::vec3(0.9f, 0.8f, 0.7f)).has_value());

  const auto command = edits::commandForTerrainPalette(terrainId, world.editor.store, second);
  ASSERT_TRUE(command.has_value());
  world.history.record(*command);

  auto description = *world.editor.store.description(terrainId);
  description.palette = second;
  const auto asset = terrain::paletteReplacementAssetJson(description, terrain::paletteHash(first));
  ASSERT_TRUE(applyReplacement(world.editor, asset));
  world.sendAddAsset(replication::packAddAsset(asset));
  EXPECT_EQ(pair.serverPalette()[0].color, glm::vec3(0.9f, 0.8f, 0.7f));

  const auto undone = world.undo();
  ASSERT_TRUE(undone.ok());
  ASSERT_TRUE(applyReplacement(world.editor, replication::unpackAddAsset(*undone.messagePayload)));
  world.sendAddAsset(*undone.messagePayload);
  EXPECT_EQ(pair.serverPalette(), first);
  EXPECT_EQ(world.editor.store.description(terrainId)->palette, first);
}

TEST(TerrainPaletteBaseHash, TheBodyRoundTripsAHashWithTheTopBitSetAndRejectsMalformedFields)
{
  const uint64_t hash = 0x8000000000000001ull;
  const auto asset = terrain::paletteReplacementAssetJson(descriptionWith(terrainId, paletteOf(2)), hash);

  EXPECT_EQ(terrain::addedTerrainFromPaletteHash(asset), std::optional<uint64_t>(hash));
  ASSERT_TRUE(terrain::parseAddedTerrain(asset).has_value());
  EXPECT_EQ(terrain::parseAddedTerrain(asset)->palette, paletteOf(2));

  const auto body = nlohmann::json::parse(asset["body"].get<std::string>());
  EXPECT_EQ(body["fromPaletteHash"], "8000000000000001");

  EXPECT_FALSE(terrain::addedTerrainFromPaletteHash(terrain::addTerrainAssetJson(descriptionWith(terrainId, {}))));

  for (const nlohmann::json bad : { nlohmann::json("8000000000000"), nlohmann::json("800000000000000g"),
                                    nlohmann::json("80000000000000010"), nlohmann::json("8000000000000001"
                                                                                       "ABCDEF"),
                                    nlohmann::json("800000000000000A"), nlohmann::json(12345) })
  {
    auto changed = asset;
    auto changedBody = body;
    changedBody["fromPaletteHash"] = bad;
    changed["body"] = changedBody.dump();
    EXPECT_FALSE(terrain::addedTerrainFromPaletteHash(changed)) << bad.dump();
  }
}

TEST(TerrainPaletteBaseHash, AZeroHashRoundTripsAndUppercaseHexFromARealPaletteHashIsRefused)
{
  const auto zero = terrain::paletteReplacementAssetJson(descriptionWith(terrainId, paletteOf(1)), 0);
  const auto zeroBody = nlohmann::json::parse(zero["body"].get<std::string>());
  EXPECT_EQ(zeroBody["fromPaletteHash"], "0000000000000000");
  EXPECT_EQ(terrain::addedTerrainFromPaletteHash(zero), std::optional<uint64_t>(0));

  Pair pair;
  auto& server = pair.world.server;
  pair.setPalette(paletteOf(1));

  const auto held = *server.store.description(terrainId);
  const uint64_t hash = terrain::paletteHash(held.palette);
  auto replaced = held;
  replaced.palette = paletteOf(2);

  auto lower = terrain::paletteReplacementAssetJson(replaced, hash);
  auto body = nlohmann::json::parse(lower["body"].get<std::string>());
  std::string text = body["fromPaletteHash"].get<std::string>();
  std::string upper = text;
  for (char& digit : upper)
  {
    digit = static_cast<char>(std::toupper(static_cast<unsigned char>(digit)));
  }

  ASSERT_NE(upper, text) << "the real hash must contain a letter digit for this test to bite";
  auto uppercase = lower;
  body["fromPaletteHash"] = upper;
  uppercase["body"] = body.dump();

  EXPECT_EQ(terrain::addedTerrainFromPaletteHash(lower), std::optional<uint64_t>(hash));
  EXPECT_FALSE(terrain::addedTerrainFromPaletteHash(uppercase));
  EXPECT_FALSE(applyReplacement(pair.world.server, uppercase));
  EXPECT_EQ(pair.serverPalette(), paletteOf(1));
  EXPECT_TRUE(applyReplacement(pair.world.server, lower));
  EXPECT_EQ(pair.serverPalette(), paletteOf(2));
}

TEST(TerrainPaletteBaseHash, AReplacementAppliesOnlyOverThePaletteItWasMadeFrom)
{
  Pair pair;
  auto& server = pair.world.server;
  pair.setPalette(paletteOf(1));

  const auto held = *server.store.description(terrainId);
  auto replaced = held;
  replaced.palette = paletteOf(3);

  EXPECT_FALSE(applyReplacement(
    server, terrain::paletteReplacementAssetJson(replaced, terrain::paletteHash(paletteOf(2)))));
  EXPECT_FALSE(applyReplacement(server, terrain::addTerrainAssetJson(replaced)));
  EXPECT_EQ(*server.store.description(terrainId), held);
  EXPECT_NE(server.assets.getByUUIDOfType(terrainId, AssetType::Terrain), nullptr);

  EXPECT_TRUE(applyReplacement(
    server, terrain::paletteReplacementAssetJson(replaced, terrain::paletteHash(held.palette))));
  EXPECT_EQ(server.store.description(terrainId)->palette, paletteOf(3));
}

TEST(TerrainPaletteBaseHash, CreatingATerrainNeedsNoHash)
{
  Side side;
  side.components = std::make_shared<ComponentRegistry>();
  const auto otherId = uuids::uuid::from_string("dddddddd-dddd-4ddd-8ddd-dddddddddddd").value();

  EXPECT_TRUE(applyReplacement(side, terrain::addTerrainAssetJson(descriptionWith(otherId, paletteOf(1))), true));
  EXPECT_NE(side.store.find(otherId), nullptr);
}

TEST(TerrainPaletteBaseHash, TheSecondOfTwoEditsMadeFromOnePaletteIsRefusedUntilRebuiltFromTheServersPalette)
{
  Pair pair;
  auto& server = pair.world.server;
  pair.setPalette(paletteOf(1));

  const auto base = *server.store.description(terrainId);
  const auto baseHash = terrain::paletteHash(base.palette);

  auto fromA = base;
  fromA.palette = paletteOf(2);
  auto fromB = base;
  fromB.palette = paletteOf(3);

  EXPECT_TRUE(applyReplacement(server, terrain::paletteReplacementAssetJson(fromA, baseHash)));
  EXPECT_FALSE(applyReplacement(server, terrain::paletteReplacementAssetJson(fromB, baseHash)));
  EXPECT_EQ(server.store.description(terrainId)->palette, paletteOf(2));

  EXPECT_TRUE(applyReplacement(
    server, terrain::paletteReplacementAssetJson(
              fromB, terrain::paletteHash(server.store.description(terrainId)->palette))));
  EXPECT_EQ(server.store.description(terrainId)->palette, paletteOf(3));
}

TEST(TerrainPaletteBaseHash, TheRecordedCommandBodiesNameThePaletteTheyReplace)
{
  Pair pair;
  auto& world = pair.world;
  pair.setPalette(paletteOf(3));

  const auto command = edits::commandForTerrainPalette(terrainId, world.editor.store, paletteOf(1));
  ASSERT_TRUE(command.has_value());
  world.history.record(*command);
  pair.setPalette(paletteOf(1));

  const auto undone = world.undo();
  ASSERT_TRUE(undone.ok());
  const auto undoAsset = replication::unpackAddAsset(*undone.messagePayload);
  EXPECT_EQ(terrain::addedTerrainFromPaletteHash(undoAsset), std::optional(terrain::paletteHash(paletteOf(1))));
  ASSERT_TRUE(applyReplacement(world.editor, undoAsset));

  const auto redone = world.redo();
  ASSERT_TRUE(redone.ok());
  const auto redoAsset = replication::unpackAddAsset(*redone.messagePayload);
  EXPECT_EQ(terrain::addedTerrainFromPaletteHash(redoAsset), std::optional(terrain::paletteHash(paletteOf(3))));
}

TEST(TerrainPaletteBaseHash, UndoThenRedoApplyInSequenceAndAnUndoOverAThirdPartyChangeIsRefused)
{
  Pair pair;
  auto& world = pair.world;
  pair.setPalette(paletteOf(3));

  const auto command = edits::commandForTerrainPalette(terrainId, world.editor.store, paletteOf(1));
  ASSERT_TRUE(command.has_value());
  world.history.record(*command);
  pair.setPalette(paletteOf(1));

  const auto undone = world.undo();
  ASSERT_TRUE(undone.ok());
  ASSERT_TRUE(applyReplacement(world.editor, replication::unpackAddAsset(*undone.messagePayload)));
  EXPECT_TRUE(applyReplacement(world.server, replication::unpackAddAsset(*undone.messagePayload)));
  EXPECT_EQ(pair.serverPalette(), paletteOf(3));

  const auto redone = world.redo();
  ASSERT_TRUE(redone.ok());
  ASSERT_TRUE(applyReplacement(world.editor, replication::unpackAddAsset(*redone.messagePayload)));
  EXPECT_TRUE(applyReplacement(world.server, replication::unpackAddAsset(*redone.messagePayload)));
  EXPECT_EQ(pair.serverPalette(), paletteOf(1));

  // Another editor changes the server's palette after this editor's last edit.
  const auto undoAgain = world.undo();
  ASSERT_TRUE(undoAgain.ok());
  auto third = *world.server.store.description(terrainId);
  third.palette = paletteOf(2);
  ASSERT_TRUE(world.server.store.applyDescription(third));

  EXPECT_FALSE(applyReplacement(world.server, replication::unpackAddAsset(*undoAgain.messagePayload)));
  EXPECT_EQ(pair.serverPalette(), paletteOf(2));
}
