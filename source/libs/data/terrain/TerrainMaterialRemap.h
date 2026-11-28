#ifndef TERRAINMATERIALREMAP_H
#define TERRAINMATERIALREMAP_H

#include "TerrainOps.h"
#include "TerrainTypes.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace terrain
{
  class TerrainChunk;
  class TerrainVolume;

  // remap[old] is the material index a sample carrying old is given.
  using MaterialRemap = std::array<uint8_t, 256>;

  [[nodiscard]] constexpr MaterialRemap identityRemap()
  {
    MaterialRemap remap{};

    for (size_t index = 0; index < remap.size(); ++index)
    {
      remap[index] = static_cast<uint8_t>(index);
    }

    return remap;
  }

  [[nodiscard]] bool isIdentity(const MaterialRemap& remap);

  // The reserved material maps to itself and nothing else maps to it, so every remapped chunk can still be built.
  [[nodiscard]] bool isValidRemap(const MaterialRemap& remap);

  // The remap that keeps painted ground looking the same when palette entry removed is erased: its samples take
  // replacement (as indexed before the removal) and every later index moves down one. nullopt for a palette over
  // maxPaletteSize, an index outside it or a replacement equal to removed.
  [[nodiscard]] std::optional<MaterialRemap> remapForRemoval(size_t paletteSize, size_t removed, size_t replacement);

  // The remap that lets samples follow their material when moveMaterial moves entry from to to. nullopt for a palette
  // over maxPaletteSize or an index outside it; from == to is the identity.
  [[nodiscard]] std::optional<MaterialRemap> remapForMove(size_t paletteSize, size_t from, size_t to);

  // The table that undoes remap. With merged unset remap must be a permutation and the result is its inverse. With
  // merged = r, the index a removal merged into another, remap must be injective on every index but r and r must share
  // its target with one of them; the result sends remap[i] back to i for each i != r and the one value nothing else
  // reaches to r. nullopt when those conditions fail or the result is not isValidRemap.
  [[nodiscard]] std::optional<MaterialRemap> invertRemap(const MaterialRemap& remap, std::optional<uint8_t> merged);

  // Runs of samples in a chunk's linear sample order: (first sample, count), sorted, non-empty and non-overlapping.
  using SampleRuns = std::vector<std::pair<uint16_t, uint16_t>>;

  struct RestoreRuns
  {
    ChunkCoord coord;
    SampleRuns runs;

    [[nodiscard]] bool operator==(const RestoreRuns&) const = default;
  };

  // Which samples carried a merged-away material before a removal. Once the inverse table has applied they carry
  // from, and those still doing so are set back to restored; a sample painted since keeps its material.
  struct MaterialRestore
  {
    uint8_t restored = reservedMaterial;
    uint8_t from = reservedMaterial;
    std::vector<RestoreRuns> chunks;

    [[nodiscard]] bool operator==(const MaterialRestore&) const = default;
  };

  // The restore rides one message so an undo stays atomic, which bounds its chunk count and encoded runs.
  inline constexpr size_t maxRestoreChunks = 16384;
  inline constexpr size_t maxRestoreBytes = 16 * 1024 * 1024;

  // Per restore entry before its runs: 3 x int32 coord, u32 run count. A run is two u16.
  inline constexpr size_t restoreEntryHeaderBytes = 3 * sizeof(int32_t) + sizeof(uint32_t);
  inline constexpr size_t restoreRunBytes = 2 * sizeof(uint16_t);

  // The bytes the entries of restore take on the wire, as maxRestoreBytes counts them.
  [[nodiscard]] size_t restoreEncodedBytes(const MaterialRestore& restore);

  // Whether restore stays within maxRestoreChunks and maxRestoreBytes, so packRemapEdit accepts it.
  [[nodiscard]] bool restoreFitsOneMessage(const MaterialRestore& restore);

  // The runs of samples in before whose material equals material; empty when none.
  [[nodiscard]] RestoreRuns restoreRunsFor(ChunkCoord coord, const TerrainChunk& before, uint8_t material);

  // remapMaterials, then restored goes onto the samples in each restore entry's runs that carry from, for every
  // entry whose chunk the volume holds. Distances are untouched, a chunk both steps change appears once, a chunk whose
  // result equals the held one is left out and the result is in z, y, x order. An entry for a chunk the volume does
  // not hold is skipped, an identity remap still restores, and a restore whose restored equals from or either is the
  // reserved index restores nothing. The volume is never mutated.
  [[nodiscard]] ChunkEdits remapAndRestore(const TerrainVolume& volume, const MaterialRemap& remap,
                                           const MaterialRestore& restore);

  ChunkEdits commitRemapAndRestore(TerrainVolume& volume, const MaterialRemap& remap, const MaterialRestore& restore);

  // Remaps every sample of every held chunk, air samples included since a later Add can expose them, and returns new
  // chunks for only the chunks whose content changed, in z, y, x order. Distances are copied unchanged and the
  // volume is never mutated. An absent chunk is air the volume does not hold, so it stays absent. Empty for an
  // invalid or identity remap.
  [[nodiscard]] ChunkEdits remapMaterials(const TerrainVolume& volume, const MaterialRemap& remap);

  // Commits remapMaterials to the volume and returns the edits it applied.
  ChunkEdits commitRemap(TerrainVolume& volume, const MaterialRemap& remap);
}

#endif //TERRAINMATERIALREMAP_H
