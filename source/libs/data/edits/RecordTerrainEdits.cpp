#include "RecordTerrainEdits.h"
#include "TerrainSetChunks.h"
#include "terrain/TerrainAddition.h"
#include "terrain/TerrainEdit.h"
#include "terrain/TerrainMaterialRemap.h"
#include "terrain/TerrainPalette.h"
#include "terrain/TerrainStore.h"
#include "terrain/TerrainVolume.h"
#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace edits {

std::optional<EditCommand> commandForTerrainStroke(
  const uuids::uuid& terrainUUID,
  const std::span<const std::pair<terrain::ChunkCoord, std::shared_ptr<const terrain::TerrainChunk>>> before,
  const terrain::TerrainVolume& volume)
{
  std::vector<TerrainStrokeChunk> chunks;
  chunks.reserve(before.size());
  std::unordered_set<terrain::ChunkCoord> seen;

  for (const auto& [coord, beforeChunk] : before)
  {
    if (!seen.insert(coord).second)
    {
      continue;
    }

    auto after = volume.chunk(coord);

    if (terrainChunksDiffer(beforeChunk, after))
    {
      chunks.push_back({ coord, beforeChunk, std::move(after) });
    }
  }

  if (chunks.empty())
  {
    return std::nullopt;
  }

  return EditCommand::terrainStroke(terrainUUID, std::move(chunks));
}

namespace {

struct RemapUndo {
  terrain::MaterialRemap remap;
  terrain::MaterialRestore restore;
};

std::optional<RemapUndo> buildRemapUndo(const terrain::MaterialRemap& remap, const std::optional<uint8_t> merged,
                                        const terrain::TerrainVolume::ChunkMap& before)
{
  const auto inverse = terrain::invertRemap(remap, merged);
  if (!inverse)
  {
    return std::nullopt;
  }

  RemapUndo undo{ *inverse, {} };
  if (!merged)
  {
    return undo;
  }

  std::vector<terrain::RestoreRuns> entries;
  // Every held chunk, not only the changed ones: a chunk the removal left alone can still carry the removed index.
  for (const auto& [coord, chunk] : before)
  {
    if (auto runs = terrain::restoreRunsFor(coord, *chunk, *merged); !runs.runs.empty())
    {
      entries.push_back(std::move(runs));
    }
  }

  // The held chunks come from an unordered map; z, y, x order (as remapMaterials uses) keeps the undo message the
  // same on every platform.
  std::sort(entries.begin(), entries.end(), [](const terrain::RestoreRuns& a, const terrain::RestoreRuns& b)
  {
    return std::tie(a.coord.z, a.coord.y, a.coord.x) < std::tie(b.coord.z, b.coord.y, b.coord.x);
  });

  if (!entries.empty())
  {
    undo.restore = { *merged, (*inverse)[remap[*merged]], std::move(entries) };
  }

  return terrain::restoreFitsOneMessage(undo.restore) ? std::optional(std::move(undo)) : std::nullopt;
}

}

std::optional<TerrainRemapPrediction> predictTerrainRemap(const uuids::uuid& terrainUUID, terrain::TerrainStore& view,
                                                         const terrain::MaterialRemap& remap,
                                                         std::vector<terrain::TerrainMaterial> palette,
                                                         const std::optional<uint8_t> merged, const uint64_t strokeId)
{
  const auto volume = view.find(terrainUUID);
  const auto* held = view.description(terrainUUID);
  if (!volume || !held || !terrain::isValidRemap(remap) || terrain::isIdentity(remap) || held->palette == palette)
  {
    return std::nullopt;
  }

  auto described = *held;
  described.palette = palette;
  if (!terrain::isValidDescription(described))
  {
    return std::nullopt;
  }

  TerrainPaletteRemap recorded{ held->palette, std::move(palette), remap };
  auto message = terrain::packRemapEdit(terrainUUID, strokeId, remap, terrain::paletteHash(recorded.before),
                                        recorded.after, terrain::MaterialRestore{});

  const auto beforeChunks = volume->snapshotChunks();
  auto remapped = terrain::remapMaterials(*volume, remap);
  std::vector<TerrainStrokeChunk> chunks;
  chunks.reserve(remapped.size());

  for (auto& [coord, chunk] : remapped)
  {
    chunks.push_back({ coord, volume->chunk(coord), chunk });
    volume->setChunk(coord, std::move(chunk));
  }

  view.applyDescription(described);

  const auto undo = buildRemapUndo(remap, merged, beforeChunks);
  if (!undo)
  {
    return TerrainRemapPrediction{ std::move(message), std::nullopt };
  }

  recorded.undoRemap = undo->remap;
  recorded.undoRestore = undo->restore;
  return TerrainRemapPrediction{ std::move(message),
                                 EditCommand::terrainPaletteRemap(terrainUUID, std::move(chunks),
                                                                  std::move(recorded)) };
}

std::optional<EditCommand> commandForTerrainAdd(const nlohmann::json& asset, const terrain::TerrainStore& store)
{
  const auto description = terrain::parseAddedTerrain(asset);
  if (!description)
  {
    return std::nullopt;
  }

  const auto volume = store.find(description->uuid);
  if (!volume)
  {
    return std::nullopt;
  }

  auto restore = makeTerrainRestore(*description, volume->snapshotChunks(), asset.value("displayName", std::string{}));

  return EditCommand::addAsset(description->uuid, AssetType::Terrain, terrainAssetPath(description->uuid), {}, {},
                               std::move(restore));
}

std::optional<EditCommand> commandForTerrainPalette(const uuids::uuid& terrainUUID, const terrain::TerrainStore& view,
                                                    std::vector<terrain::TerrainMaterial> palette)
{
  const auto* current = view.description(terrainUUID);
  if (!current || current->palette == palette)
  {
    return std::nullopt;
  }

  auto replaced = *current;
  replaced.palette = std::move(palette);
  if (!terrain::isValidDescription(replaced))
  {
    return std::nullopt;
  }

  const auto before = terrain::paletteReplacementAssetJson(*current, terrain::paletteHash(replaced.palette));
  const auto after = terrain::paletteReplacementAssetJson(replaced, terrain::paletteHash(current->palette));
  const std::string path = before.value("path", std::string{});

  return EditCommand::replaceAsset(terrainUUID, AssetType::Terrain, path, {}, before.value("body", std::string{}),
                                   path, {}, after.value("body", std::string{}));
}

}
