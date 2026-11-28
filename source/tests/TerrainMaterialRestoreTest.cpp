#include <gtest/gtest.h>

#include "terrain/TerrainChunk.h"
#include "terrain/TerrainEdit.h"
#include "terrain/TerrainEditApply.h"
#include "terrain/TerrainMaterialRemap.h"
#include "terrain/TerrainPalette.h"
#include "terrain/TerrainStore.h"
#include "terrain/TerrainTypes.h"
#include "terrain/TerrainVolume.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  using terrain::ChunkCoord;
  using terrain::MaterialRemap;
  using terrain::MaterialRestore;
  using terrain::RestoreRuns;

  const auto terrainId = uuids::uuid::from_string("44444444-4444-4444-8444-444444444444").value();

  std::vector<terrain::TerrainMaterial> paletteOf(const size_t count)
  {
    std::vector<terrain::TerrainMaterial> palette;

    for (size_t i = 0; i < count; ++i)
    {
      palette.push_back({ .name = "m" + std::to_string(i), .color = glm::vec3(0.5f) });
    }

    return palette;
  }

  std::shared_ptr<const terrain::TerrainChunk> chunkOf(const std::function<uint8_t(int)>& material)
  {
    std::vector<int16_t> distances(terrain::samplesPerChunk, -50);
    std::vector<uint8_t> materials(terrain::samplesPerChunk);

    for (int i = 0; i < terrain::samplesPerChunk; ++i)
    {
      materials[static_cast<size_t>(i)] = material(i);
    }

    return terrain::TerrainChunk::dense(std::move(distances), std::move(materials));
  }

  uint8_t materialOf(const std::shared_ptr<const terrain::TerrainChunk>& chunk, const int index)
  {
    return chunk->materialAtIndex(index);
  }

  bool accepted(const net::Message& message)
  {
    return terrain::unpackTerrainEdit(message).has_value();
  }

  MaterialRemap swapRemap(const uint8_t first, const uint8_t second)
  {
    auto remap = terrain::identityRemap();
    remap[first] = second;
    remap[second] = first;
    return remap;
  }

  MaterialRestore restoreOf(const uint8_t restored, const uint8_t from, std::vector<RestoreRuns> chunks)
  {
    return { restored, from, std::move(chunks) };
  }

  MaterialRestore sampleRestore()
  {
    return restoreOf(2, 1, { { { 0, 0, 0 }, { { 0, 3 }, { 10, 1 } } }, { { -4, 5, 6 }, { { 32000, 768 } } } });
  }

  net::Message packRestore(const MaterialRestore& restore, const MaterialRemap& remap = swapRemap(0, 1))
  {
    return terrain::packRemapEdit(terrainId, 1, remap, 9, paletteOf(2), restore);
  }
}

TEST(TerrainInvertRemap, AMoveInvertsToTheReverseMove)
{
  for (const auto& [size, from, to] : std::vector<std::tuple<size_t, size_t, size_t>>{ { 5, 0, 4 }, { 5, 4, 0 },
                                                                                          { 5, 1, 3 }, { 5, 3, 1 },
                                                                                          { 8, 2, 3 }, { 16, 0, 15 } })
  {
    const auto move = terrain::remapForMove(size, from, to);
    ASSERT_TRUE(move.has_value());

    const auto inverse = terrain::invertRemap(*move, std::nullopt);
    ASSERT_TRUE(inverse.has_value()) << from << "->" << to;
    EXPECT_EQ(*inverse, *terrain::remapForMove(size, to, from)) << from << "->" << to;
  }
}

TEST(TerrainInvertRemap, ARemovalInvertsEveryAfterIndexBackAndTheMergedOneToItself)
{
  const size_t size = 6;

  for (const auto& [removed, replacement] : std::vector<std::pair<size_t, size_t>>{ { 2, 1 }, { 2, 4 }, { 0, 3 },
                                                                                       { 5, 0 }, { 3, 5 } })
  {
    const auto table = terrain::remapForRemoval(size, removed, replacement);
    ASSERT_TRUE(table.has_value());

    const auto inverse = terrain::invertRemap(*table, static_cast<uint8_t>(removed));
    ASSERT_TRUE(inverse.has_value()) << removed << "," << replacement;
    EXPECT_TRUE(terrain::isValidRemap(*inverse));

    for (size_t after = 0; after + 1 < size; ++after)
    {
      EXPECT_EQ((*inverse)[after], after < removed ? after : after + 1) << removed << "," << after;
    }

    // The replacement's samples come back as the replacement, not the removed index.
    EXPECT_EQ((*inverse)[(*table)[replacement]], replacement) << removed << "," << replacement;

    // Applying the removal and then its inverse maps every index but the removed one to itself.
    for (size_t index = 0; index < size; ++index)
    {
      if (index != removed)
      {
        EXPECT_EQ((*inverse)[(*table)[index]], index) << removed << "," << index;
      }
    }
  }
}

TEST(TerrainInvertRemap, RefusesWhatIsNotInvertible)
{
  const auto removal = *terrain::remapForRemoval(6, 2, 1);
  const auto move = *terrain::remapForMove(6, 1, 4);

  EXPECT_FALSE(terrain::invertRemap(removal, std::nullopt).has_value());
  EXPECT_TRUE(terrain::invertRemap(move, std::nullopt).has_value());

  // 4 merges into nothing here, so the table has no collision to resolve.
  EXPECT_FALSE(terrain::invertRemap(move, 4).has_value());
  EXPECT_FALSE(terrain::invertRemap(removal, 3).has_value());
  EXPECT_FALSE(terrain::invertRemap(removal, terrain::reservedMaterial).has_value());

  auto invalid = terrain::identityRemap();
  invalid[terrain::reservedMaterial] = 0;
  invalid[0] = terrain::reservedMaterial;
  EXPECT_FALSE(terrain::invertRemap(invalid, std::nullopt).has_value());

  // Index 3 maps onto the reserved index, which no other entry collides with, so only the validity check refuses it.
  auto ontoReserved = terrain::identityRemap();
  ontoReserved[3] = terrain::reservedMaterial;
  EXPECT_FALSE(terrain::invertRemap(ontoReserved, 3).has_value());
}

TEST(TerrainRestoreRuns, AChunkGivesRunsThatMergeAdjacentSamples)
{
  const auto chunk = chunkOf([](const int i)
  {
    const bool hit = i == 0 || i == 1 || i == 2 || i == 7 || i == terrain::samplesPerChunk - 1;
    return static_cast<uint8_t>(hit ? 2 : 1);
  });

  const auto runs = terrain::restoreRunsFor({ 3, -1, 0 }, *chunk, 2);
  EXPECT_EQ(runs.coord, (ChunkCoord{ 3, -1, 0 }));
  EXPECT_EQ(runs.runs, (terrain::SampleRuns{ { 0, 3 }, { 7, 1 }, { terrain::samplesPerChunk - 1, 1 } }));

  EXPECT_TRUE(terrain::restoreRunsFor({}, *chunk, 9).runs.empty());
}

TEST(TerrainRestoreRuns, AUniformChunkIsOneRunOrNone)
{
  const auto uniform = terrain::TerrainChunk::uniform(-50, 3);

  EXPECT_EQ(terrain::restoreRunsFor({}, *uniform, 3).runs,
            (terrain::SampleRuns{ { 0, static_cast<uint16_t>(terrain::samplesPerChunk) } }));
  EXPECT_TRUE(terrain::restoreRunsFor({}, *uniform, 2).runs.empty());
}

TEST(TerrainRemapAndRestore, SetsRestoredOnlyOnRunSamplesThatCarryFromAndCombinesWithTheRemap)
{
  terrain::TerrainVolume volume;
  // 4 -> 5 by the table; samples 0..3 carry 1 or 3 and the run covers 0..3.
  const auto held = chunkOf([](const int i) { return static_cast<uint8_t>(i < 4 ? (i == 2 ? 3 : 1) : 4); });
  volume.setChunk({ 0, 0, 0 }, held);
  const uint64_t revision = volume.revision();

  auto table = terrain::identityRemap();
  table[4] = 5;
  const auto restore = restoreOf(2, 1, { { { 0, 0, 0 }, { { 0, 4 } } } });

  const auto edits = terrain::remapAndRestore(volume, table, restore);

  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(volume.revision(), revision);
  EXPECT_EQ(volume.chunk({ 0, 0, 0 }), held);
  const auto& chunk = edits[0].second;
  EXPECT_EQ(materialOf(chunk, 0), 2);
  EXPECT_EQ(materialOf(chunk, 1), 2);
  EXPECT_EQ(materialOf(chunk, 2), 3);
  EXPECT_EQ(materialOf(chunk, 3), 2);
  EXPECT_EQ(materialOf(chunk, 4), 5);
  EXPECT_TRUE(std::ranges::equal(chunk->distances(), held->distances()));
}

TEST(TerrainRemapAndRestore, AnIdentityTableStillRestoresAndAnAbsentChunkIsSkipped)
{
  terrain::TerrainVolume volume;
  volume.setChunk({ 0, 0, 0 }, chunkOf([](const int) { return static_cast<uint8_t>(1); }));

  const auto restore = restoreOf(2, 1, { { { 0, 0, 0 }, { { 5, 2 } } }, { { 7, 7, 7 }, { { 0, 10 } } } });
  const auto edits = terrain::remapAndRestore(volume, terrain::identityRemap(), restore);

  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(edits[0].first, (ChunkCoord{ 0, 0, 0 }));
  EXPECT_EQ(materialOf(edits[0].second, 4), 1);
  EXPECT_EQ(materialOf(edits[0].second, 5), 2);
  EXPECT_EQ(materialOf(edits[0].second, 6), 2);
  EXPECT_EQ(materialOf(edits[0].second, 7), 1);

  // Positive control: the same restore on a chunk nothing carries from changes nothing.
  terrain::TerrainVolume other;
  other.setChunk({ 0, 0, 0 }, chunkOf([](const int) { return static_cast<uint8_t>(3); }));
  EXPECT_TRUE(terrain::remapAndRestore(other, terrain::identityRemap(), restore).empty());
}

TEST(TerrainRemapAndRestore, ARestoreWithEqualOrReservedIndicesRestoresNothingButTheRemapStillApplies)
{
  terrain::TerrainVolume volume;
  volume.setChunk({ 0, 0, 0 }, chunkOf([](const int i) { return static_cast<uint8_t>(i < 4 ? 1 : 4); }));
  const std::vector<RestoreRuns> runs{ { { 0, 0, 0 }, { { 0, 4 } } } };

  // Positive control: a real restore changes the chunk.
  const auto control = terrain::remapAndRestore(volume, terrain::identityRemap(), restoreOf(2, 1, runs));
  ASSERT_EQ(control.size(), 1u);
  EXPECT_EQ(materialOf(control[0].second, 0), 2);

  for (const auto& restore : { restoreOf(1, 1, runs), restoreOf(terrain::reservedMaterial, 1, runs),
                               restoreOf(2, terrain::reservedMaterial, runs) })
  {
    EXPECT_TRUE(terrain::remapAndRestore(volume, terrain::identityRemap(), restore).empty());
  }

  auto table = terrain::identityRemap();
  table[4] = 5;
  const auto edits = terrain::remapAndRestore(volume, table, restoreOf(1, 1, runs));
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(materialOf(edits[0].second, 0), 1);
  EXPECT_EQ(materialOf(edits[0].second, 4), 5);
}

TEST(TerrainRemapAndRestore, AChunkWhoseResultEqualsTheHeldChunkIsNotReturned)
{
  terrain::TerrainVolume volume;
  volume.setChunk({ 0, 0, 0 }, chunkOf([](const int i) { return static_cast<uint8_t>(i < 4 ? 2 : 1); }));

  // The table sends 2 to 1 and the restore sets samples 0..3 back to 2, which is what the volume already holds.
  auto table = terrain::identityRemap();
  table[2] = 1;

  EXPECT_TRUE(terrain::remapAndRestore(volume, table, restoreOf(2, 1, { { { 0, 0, 0 }, { { 0, 4 } } } })).empty());

  // Positive control: a run one sample short leaves sample 3 changed.
  const auto edits = terrain::remapAndRestore(volume, table, restoreOf(2, 1, { { { 0, 0, 0 }, { { 0, 3 } } } }));
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(materialOf(edits[0].second, 2), 2);
  EXPECT_EQ(materialOf(edits[0].second, 3), 1);
}

TEST(TerrainRemapAndRestore, AUniformChunkExpandsWhenTheRunsCoverPartOfIt)
{
  terrain::TerrainVolume volume;
  volume.setChunk({ 0, 0, 0 }, terrain::TerrainChunk::uniform(-50, 1));

  const auto edits = terrain::remapAndRestore(volume, terrain::identityRemap(),
                                              restoreOf(2, 1, { { { 0, 0, 0 }, { { 10, 5 } } } }));

  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(materialOf(edits[0].second, 9), 1);
  EXPECT_EQ(materialOf(edits[0].second, 10), 2);
  EXPECT_EQ(materialOf(edits[0].second, 14), 2);
  EXPECT_EQ(materialOf(edits[0].second, 15), 1);
  EXPECT_EQ(edits[0].second->distanceAtIndex(12), -50);
}

TEST(TerrainRemapAndRestore, ResultIsInZYXOrderWithEachCoordinateOnce)
{
  terrain::TerrainVolume volume;
  const std::vector<ChunkCoord> coords{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 }, { 2, 0, 0 } };
  for (const auto& coord : coords)
  {
    volume.setChunk(coord, terrain::TerrainChunk::uniform(-50, 1));
  }

  auto table = terrain::identityRemap();
  table[1] = 6;
  MaterialRestore restore;
  restore.restored = 2;
  restore.from = 6;
  for (const auto& coord : coords)
  {
    restore.chunks.push_back({ coord, { { 0, 1 } } });
  }

  const auto edits = terrain::remapAndRestore(volume, table, restore);

  ASSERT_EQ(edits.size(), coords.size());
  for (size_t i = 1; i < edits.size(); ++i)
  {
    const auto& a = edits[i - 1].first;
    const auto& b = edits[i].first;
    EXPECT_TRUE(std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x)) << i;
  }
  EXPECT_EQ(materialOf(edits[0].second, 0), 2);
  EXPECT_EQ(materialOf(edits[0].second, 1), 6);
}

namespace {
  struct UndoEnv
  {
    terrain::TerrainStore store;
    std::shared_ptr<terrain::TerrainVolume> volume;
    std::vector<terrain::TerrainMaterial> before = paletteOf(4);
    std::vector<terrain::TerrainMaterial> after{ before[0], before[1], before[3] };
    const ChunkCoord coordA{ 0, 0, 0 };
    const ChunkCoord coordB{ 1, 0, 0 };
    const ChunkCoord coordC{ 2, 0, 0 };
    std::shared_ptr<const terrain::TerrainChunk> chunkA;
    std::shared_ptr<const terrain::TerrainChunk> chunkB;
    MaterialRemap doTable;

    UndoEnv()
    {
      volume = store.create({ .uuid = terrainId, .voxelSize = 2.5f, .palette = before });
      chunkA = chunkOf([](const int i)
      {
        static constexpr uint8_t pattern[] = { 1, 2, 3, 2, 1 };
        return pattern[i % 5];
      });
      chunkB = terrain::TerrainChunk::uniform(-50, 3);

      const uint32_t revision = store.nextRevision(terrainId);
      store.setChunk(terrainId, coordA, chunkA, revision);
      store.setChunk(terrainId, coordB, chunkB, revision);

      doTable = *terrain::remapForRemoval(4, 2, 1);
    }

    [[nodiscard]] terrain::TerrainEditPayload edit(const MaterialRemap& table, const uint64_t hash,
                                                   const std::vector<terrain::TerrainMaterial>& palette,
                                                   MaterialRestore restore = {}) const
    {
      terrain::TerrainEditPayload payload;
      payload.terrain = terrainId;
      payload.kind = terrain::TerrainEditKind::remapMaterials;
      payload.remap = table;
      payload.paletteHash = hash;
      payload.palette = palette;
      payload.restore = std::move(restore);
      return payload;
    }

    void removeIndexTwo()
    {
      const auto result = terrain::applyTerrainEdit(store, edit(doTable, terrain::paletteHash(before), after));
      ASSERT_EQ(result.refusal, terrain::TerrainEditRefusal::none);
    }

    [[nodiscard]] MaterialRestore undoRestore() const
    {
      std::vector<RestoreRuns> entries;
      for (const auto& [coord, chunk] : { std::pair{ coordA, chunkA }, std::pair{ coordB, chunkB } })
      {
        auto runs = terrain::restoreRunsFor(coord, *chunk, 2);
        if (!runs.runs.empty())
        {
          entries.push_back(std::move(runs));
        }
      }

      return restoreOf(2, 1, std::move(entries));
    }
  };
}

TEST(TerrainRestoreApply, UndoingARemovalRestoresItsSamplesAndKeepsLaterPaintsMeaning)
{
  UndoEnv env;
  env.removeIndexTwo();

  // After the removal old 2 reads 1 and old 3 reads 2.
  EXPECT_EQ(materialOf(env.volume->chunk(env.coordA), 1), 1);
  EXPECT_EQ(materialOf(env.volume->chunk(env.coordA), 2), 2);

  // Another editor paints ground with after-index 2 into a chunk the removal never touched.
  env.store.setChunk(terrainId, env.coordC, terrain::TerrainChunk::uniform(-50, 2), env.store.nextRevision(terrainId));

  // Positive control: a stale before-palette hash is refused and changes nothing.
  const auto restore = env.undoRestore();
  const auto inverse = terrain::invertRemap(env.doTable, 2);
  ASSERT_TRUE(inverse.has_value());
  const auto chunksNow = env.volume->snapshotChunks();
  const auto stale = terrain::applyTerrainEdit(env.store, env.edit(*inverse, terrain::paletteHash(env.before),
                                                                   env.before, restore));
  EXPECT_EQ(stale.refusal, terrain::TerrainEditRefusal::paletteChanged);
  EXPECT_TRUE(stale.changed.empty());
  EXPECT_EQ(env.volume->snapshotChunks(), chunksNow);
  EXPECT_EQ(env.store.description(terrainId)->palette, env.after);

  const uint32_t next = env.store.nextRevision(terrainId);
  const auto result = terrain::applyTerrainEdit(env.store, env.edit(*inverse, terrain::paletteHash(env.after),
                                                                    env.before, restore));

  ASSERT_EQ(result.refusal, terrain::TerrainEditRefusal::none);
  EXPECT_TRUE(result.paletteReplaced);
  EXPECT_EQ(env.store.description(terrainId)->palette, env.before);
  EXPECT_EQ(result.revision, next + 1);
  EXPECT_EQ(result.changed.size(), 3u);
  for (const auto& coord : result.changed)
  {
    EXPECT_EQ(env.store.revision(terrainId, coord), result.revision);
  }

  const auto a = env.volume->chunk(env.coordA);
  for (int i = 0; i < terrain::samplesPerChunk; ++i)
  {
    ASSERT_EQ(materialOf(a, i), materialOf(env.chunkA, i)) << i;
  }

  const auto b = env.volume->chunk(env.coordB);
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(materialOf(b, 0), 3);
  EXPECT_EQ(materialOf(b, terrain::samplesPerChunk - 1), 3);

  const auto c = env.volume->chunk(env.coordC);
  ASSERT_NE(c, nullptr);
  EXPECT_EQ(materialOf(c, 0), 3);
  EXPECT_EQ(materialOf(c, terrain::samplesPerChunk - 1), 3);
}

TEST(TerrainRestoreApply, AnIdentityTableWithARestoreAppliesAndAnEntryForAnAbsentChunkIsSkipped)
{
  UndoEnv env;
  env.removeIndexTwo();

  auto restore = restoreOf(2, 1, { terrain::restoreRunsFor(env.coordA, *env.chunkA, 2) });
  restore.chunks.push_back({ { 9, 9, 9 }, { { 0, 100 } } });

  const auto result = terrain::applyTerrainEdit(
    env.store, env.edit(terrain::identityRemap(), terrain::paletteHash(env.after), env.after, restore));

  ASSERT_EQ(result.refusal, terrain::TerrainEditRefusal::none);
  ASSERT_EQ(result.changed.size(), 1u);
  EXPECT_EQ(result.changed[0], env.coordA);
  EXPECT_EQ(materialOf(env.volume->chunk(env.coordA), 1), 2);
  EXPECT_EQ(env.volume->chunk({ 9, 9, 9 }), nullptr);

  // Without the restore the same identity edit is invalid.
  EXPECT_EQ(terrain::applyTerrainEdit(env.store, env.edit(terrain::identityRemap(), terrain::paletteHash(env.after),
                                                          env.after)).refusal,
            terrain::TerrainEditRefusal::invalidOp);
}

TEST(TerrainRestoreApply, ARefusedRemapRestampsWhatItsRestoreWouldHaveChanged)
{
  UndoEnv env;
  env.removeIndexTwo();

  const auto restore = restoreOf(2, 1, { terrain::restoreRunsFor(env.coordA, *env.chunkA, 2) });
  const uint32_t next = env.store.nextRevision(terrainId);
  const auto coords = terrain::restampRefusedRemap(
    env.store, env.edit(terrain::identityRemap(), terrain::paletteHash(env.after) ^ 1, env.after, restore));

  ASSERT_EQ(coords.size(), 1u);
  EXPECT_EQ(coords[0], env.coordA);
  EXPECT_EQ(env.store.revision(terrainId, env.coordA), next + 1);
}

TEST(TerrainRestoreWire, ARestoreRoundTripsAndAPlainRemapStillDoes)
{
  const auto restore = sampleRestore();
  const auto payload = terrain::unpackTerrainEdit(packRestore(restore));

  ASSERT_TRUE(payload.has_value());
  EXPECT_EQ(payload->restore, restore);
  EXPECT_EQ(payload->remap, swapRemap(0, 1));
  EXPECT_EQ(payload->paletteHash, 9u);
  EXPECT_EQ(payload->palette, paletteOf(2));

  const auto plain = terrain::unpackTerrainEdit(packRestore({}));
  ASSERT_TRUE(plain.has_value());
  EXPECT_EQ(plain->restore, MaterialRestore{});

  // An identity table is malformed alone and valid with a restore.
  EXPECT_FALSE(accepted(packRestore({}, terrain::identityRemap())));
  EXPECT_TRUE(accepted(packRestore(restore, terrain::identityRemap())));
}

TEST(TerrainRestoreWire, RefusesEachMalformedRestore)
{
  const auto with = [](const std::function<void(MaterialRestore&)>& change)
  {
    auto restore = sampleRestore();
    change(restore);
    return accepted(packRestore(restore));
  };

  EXPECT_TRUE(with([](MaterialRestore&) {}));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.restored = terrain::reservedMaterial; }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.from = terrain::reservedMaterial; }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.from = r.restored; }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.chunks[1].coord = r.chunks[0].coord; }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.chunks[1].coord.x = terrain::maxChunkCoord + 1; }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.chunks[0].runs.clear(); }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.chunks[0].runs[0].second = 0; }));
  EXPECT_FALSE(with([](MaterialRestore& r) { std::swap(r.chunks[0].runs[0], r.chunks[0].runs[1]); }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.chunks[0].runs[1] = { 2, 4 }; }));
  EXPECT_FALSE(with([](MaterialRestore& r) { r.chunks[1].runs[0] = { 32000, 769 }; }));
  EXPECT_FALSE(with([](MaterialRestore& r)
  {
    terrain::SampleRuns many;
    for (int i = 0; i < terrain::samplesPerChunk / 2 + 2; ++i)
    {
      many.emplace_back(static_cast<uint16_t>(i * 2), 1);
    }
    r.chunks[0].runs = many;
  }));

  // Positive control: the largest alternating run list is accepted.
  EXPECT_TRUE(with([](MaterialRestore& r)
  {
    terrain::SampleRuns many;
    for (int i = 0; i < terrain::samplesPerChunk / 2; ++i)
    {
      many.emplace_back(static_cast<uint16_t>(i * 2), 1);
    }
    r.chunks[0].runs = many;
  }));

  // An empty restore must leave both indices reserved.
  EXPECT_FALSE(with([](MaterialRestore& r) { r.chunks.clear(); }));
  EXPECT_TRUE(with([](MaterialRestore& r) { r = {}; }));
}

TEST(TerrainRestoreWire, RefusesAnEntryCountTheMessageCannotHold)
{
  const auto message = packRestore(sampleRestore());
  std::vector<uint8_t> bytes(message.bytes().begin(), message.bytes().end());

  // The entry count is 4 bytes followed by the two entries' fixed headers and runs.
  const size_t entriesAt = bytes.size() - (4 + (12 + 4 + 8) + (12 + 4 + 4));
  EXPECT_EQ(bytes[entriesAt], 2);
  EXPECT_TRUE(accepted(net::Message(net::MessageType::terrainEdit, bytes)));

  bytes[entriesAt] = 200;
  EXPECT_FALSE(accepted(net::Message(net::MessageType::terrainEdit, bytes)));

  bytes[entriesAt] = 2;
  bytes[entriesAt + 1] = 1;
  EXPECT_FALSE(accepted(net::Message(net::MessageType::terrainEdit, bytes)));
}

TEST(TerrainRestoreWire, PackThrowsPastTheLimits)
{
  MaterialRestore tooMany;
  tooMany.restored = 2;
  tooMany.from = 1;
  for (size_t i = 0; i <= terrain::maxRestoreChunks; ++i)
  {
    tooMany.chunks.push_back({ { static_cast<int32_t>(i), 0, 0 }, { { 0, 1 } } });
  }
  EXPECT_THROW(static_cast<void>(packRestore(tooMany)), std::length_error);

  // Positive control: exactly the chunk limit packs.
  tooMany.chunks.pop_back();
  EXPECT_NO_THROW(static_cast<void>(packRestore(tooMany)));

  MaterialRestore tooBig;
  tooBig.restored = 2;
  tooBig.from = 1;
  terrain::SampleRuns runs;
  for (int i = 0; i < terrain::samplesPerChunk / 2; ++i)
  {
    runs.emplace_back(static_cast<uint16_t>(i * 2), 1);
  }
  for (size_t i = 0; i < 300; ++i)
  {
    tooBig.chunks.push_back({ { static_cast<int32_t>(i), 0, 0 }, runs });
  }
  EXPECT_THROW(static_cast<void>(packRestore(tooBig)), std::length_error);
}
