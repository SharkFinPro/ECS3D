#include "TerrainMaterialRemap.h"
#include "TerrainChunk.h"
#include "TerrainParallel.h"
#include "TerrainStore.h"
#include "TerrainVolume.h"
#include <algorithm>
#include <memory>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace terrain
{
  namespace
  {
    std::shared_ptr<const TerrainChunk> remapChunk(const TerrainChunk& chunk, const MaterialRemap& remap)
    {
      const auto materials = chunk.materials();

      if (std::ranges::all_of(materials, [&remap](const uint8_t material) { return remap[material] == material; }))
      {
        return nullptr;
      }

      if (chunk.isUniform())
      {
        return TerrainChunk::uniform(chunk.distances().front(), remap[materials.front()]);
      }

      std::vector<uint8_t> remapped(materials.size());
      std::ranges::transform(materials, remapped.begin(), [&remap](const uint8_t material) { return remap[material]; });

      return TerrainChunk::dense(std::vector<int16_t>(chunk.distances().begin(), chunk.distances().end()),
                                 std::move(remapped));
    }

    // Null when no sample of the runs carries from.
    std::shared_ptr<const TerrainChunk> restoreChunk(const TerrainChunk& chunk, const SampleRuns& runs,
                                                     const uint8_t from, const uint8_t restored)
    {
      const auto materials = chunk.materials();
      const bool uniform = chunk.isUniform();

      if (uniform && materials.front() != from)
      {
        return nullptr;
      }

      std::vector<uint8_t> next;
      bool changed = false;

      for (const auto& [first, count] : runs)
      {
        const size_t end = std::min(static_cast<size_t>(first) + count, static_cast<size_t>(samplesPerChunk));

        for (size_t index = first; index < end; ++index)
        {
          if ((uniform ? materials.front() : materials[index]) != from)
          {
            continue;
          }

          if (next.empty())
          {
            next = uniform ? std::vector<uint8_t>(samplesPerChunk, materials.front())
                           : std::vector<uint8_t>(materials.begin(), materials.end());
          }

          next[index] = restored;
          changed = true;
        }
      }

      if (!changed)
      {
        return nullptr;
      }

      std::vector<int16_t> distances(chunk.distances().begin(), chunk.distances().end());
      const int16_t fill = distances.front();
      distances.resize(samplesPerChunk, fill);

      return TerrainChunk::dense(std::move(distances), std::move(next));
    }
  }

  std::optional<MaterialRemap> invertRemap(const MaterialRemap& remap, const std::optional<uint8_t> merged)
  {
    if (!isValidRemap(remap) || (merged && *merged == reservedMaterial))
    {
      return std::nullopt;
    }

    std::array<int, 256> source;
    source.fill(-1);

    for (size_t index = 0; index < remap.size(); ++index)
    {
      if (merged && index == *merged)
      {
        continue;
      }

      if (source[remap[index]] != -1)
      {
        return std::nullopt;
      }

      source[remap[index]] = static_cast<int>(index);
    }

    if (merged)
    {
      if (source[remap[*merged]] == -1)
      {
        return std::nullopt;
      }

      const auto missed = std::ranges::find(source, -1);
      if (missed == source.end())
      {
        return std::nullopt;
      }

      *missed = *merged;
    }
    else if (std::ranges::find(source, -1) != source.end())
    {
      return std::nullopt;
    }

    MaterialRemap inverse{};
    for (size_t value = 0; value < inverse.size(); ++value)
    {
      inverse[value] = static_cast<uint8_t>(source[value]);
    }

    return isValidRemap(inverse) ? std::optional<MaterialRemap>(inverse) : std::nullopt;
  }

  RestoreRuns restoreRunsFor(const ChunkCoord coord, const TerrainChunk& before, const uint8_t material)
  {
    RestoreRuns result{ coord, {} };
    const auto materials = before.materials();

    if (before.isUniform())
    {
      if (materials.front() == material)
      {
        result.runs.emplace_back(0, static_cast<uint16_t>(samplesPerChunk));
      }

      return result;
    }

    for (size_t index = 0; index < materials.size(); ++index)
    {
      if (materials[index] != material)
      {
        continue;
      }

      if (!result.runs.empty() && result.runs.back().first + result.runs.back().second == static_cast<int>(index))
      {
        ++result.runs.back().second;
      }
      else
      {
        result.runs.emplace_back(static_cast<uint16_t>(index), 1);
      }
    }

    return result;
  }

  size_t restoreEncodedBytes(const MaterialRestore& restore)
  {
    size_t bytes = 0;

    for (const RestoreRuns& entry : restore.chunks)
    {
      bytes += restoreEntryHeaderBytes + entry.runs.size() * restoreRunBytes;
    }

    return bytes;
  }

  bool restoreFitsOneMessage(const MaterialRestore& restore)
  {
    return restore.chunks.size() <= maxRestoreChunks && restoreEncodedBytes(restore) <= maxRestoreBytes;
  }

  bool isIdentity(const MaterialRemap& remap)
  {
    return remap == identityRemap();
  }

  bool isValidRemap(const MaterialRemap& remap)
  {
    for (size_t index = 0; index < remap.size(); ++index)
    {
      if ((index == reservedMaterial) != (remap[index] == reservedMaterial))
      {
        return false;
      }
    }

    return true;
  }

  std::optional<MaterialRemap> remapForRemoval(const size_t paletteSize, const size_t removed,
                                               const size_t replacement)
  {
    if (paletteSize > maxPaletteSize || removed >= paletteSize || replacement >= paletteSize || replacement == removed)
    {
      return std::nullopt;
    }

    MaterialRemap remap = identityRemap();

    for (size_t index = removed + 1; index < reservedMaterial; ++index)
    {
      remap[index] = static_cast<uint8_t>(index - 1);
    }

    remap[removed] = static_cast<uint8_t>(replacement < removed ? replacement : replacement - 1);

    return remap;
  }

  std::optional<MaterialRemap> remapForMove(const size_t paletteSize, const size_t from, const size_t to)
  {
    if (paletteSize > maxPaletteSize || from >= paletteSize || to >= paletteSize)
    {
      return std::nullopt;
    }

    MaterialRemap remap = identityRemap();

    for (size_t index = std::min(from, to); index <= std::max(from, to); ++index)
    {
      remap[index] = static_cast<uint8_t>(from < to ? index - 1 : index + 1);
    }

    remap[from] = static_cast<uint8_t>(to);

    return remap;
  }

  ChunkEdits remapMaterials(const TerrainVolume& volume, const MaterialRemap& remap)
  {
    if (!isValidRemap(remap) || isIdentity(remap))
    {
      return {};
    }

    std::vector<std::pair<ChunkCoord, std::shared_ptr<const TerrainChunk>>> held(volume.chunks().begin(),
                                                                                 volume.chunks().end());
    std::ranges::sort(held, [](const auto& a, const auto& b)
    {
      return std::tie(a.first.z, a.first.y, a.first.x) < std::tie(b.first.z, b.first.y, b.first.x);
    });

    std::vector<std::shared_ptr<const TerrainChunk>> remapped(held.size());

    parallelFor(static_cast<int>(held.size()), [&](const int index)
    {
      const auto& chunk = held[static_cast<size_t>(index)].second;
      if (chunk)
      {
        remapped[static_cast<size_t>(index)] = remapChunk(*chunk, remap);
      }
    });

    ChunkEdits edits;

    for (size_t index = 0; index < held.size(); ++index)
    {
      if (remapped[index])
      {
        edits.emplace_back(held[index].first, std::move(remapped[index]));
      }
    }

    return edits;
  }

  ChunkEdits remapAndRestore(const TerrainVolume& volume, const MaterialRemap& remap, const MaterialRestore& restore)
  {
    ChunkEdits edits = remapMaterials(volume, remap);

    if (restore.chunks.empty() || restore.restored == reservedMaterial || restore.from == reservedMaterial ||
        restore.restored == restore.from)
    {
      return edits;
    }

    std::unordered_map<ChunkCoord, size_t> slot;
    slot.reserve(edits.size());
    for (size_t index = 0; index < edits.size(); ++index)
    {
      slot.emplace(edits[index].first, index);
    }

    for (const RestoreRuns& entry : restore.chunks)
    {
      const auto found = slot.find(entry.coord);
      const std::shared_ptr<const TerrainChunk> base =
        found != slot.end() ? edits[found->second].second : volume.chunk(entry.coord);

      if (!base)
      {
        continue;
      }

      auto restored = restoreChunk(*base, entry.runs, restore.from, restore.restored);
      if (!restored)
      {
        continue;
      }

      if (found != slot.end())
      {
        edits[found->second].second = std::move(restored);
      }
      else
      {
        slot.emplace(entry.coord, edits.size());
        edits.emplace_back(entry.coord, std::move(restored));
      }
    }

    std::erase_if(edits, [&volume](const auto& edit)
    {
      const auto held = volume.chunk(edit.first);
      return held == edit.second || (held && held->hash() == edit.second->hash());
    });

    std::ranges::sort(edits, [](const auto& a, const auto& b)
    {
      return std::tie(a.first.z, a.first.y, a.first.x) < std::tie(b.first.z, b.first.y, b.first.x);
    });

    return edits;
  }

  ChunkEdits commitRemapAndRestore(TerrainVolume& volume, const MaterialRemap& remap, const MaterialRestore& restore)
  {
    auto edits = remapAndRestore(volume, remap, restore);
    commit(volume, edits);
    return edits;
  }

  ChunkEdits commitRemap(TerrainVolume& volume, const MaterialRemap& remap)
  {
    auto edits = remapMaterials(volume, remap);
    commit(volume, edits);
    return edits;
  }
}
