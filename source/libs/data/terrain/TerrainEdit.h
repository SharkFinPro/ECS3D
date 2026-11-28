#ifndef TERRAINEDIT_H
#define TERRAINEDIT_H

#include "TerrainBrush.h"
#include "TerrainChunk.h"
#include "TerrainMaterialRemap.h"
#include "TerrainStore.h"
#include "TerrainTypes.h"
#include <Protocol.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <uuid.h>
#include <vector>

namespace terrain
{
  enum class TerrainEditKind : uint8_t { brush, redistance, setChunks, remapMaterials };

  struct SetChunkEntry
  {
    ChunkCoord coord;
    // Null means air.
    std::shared_ptr<const TerrainChunk> chunk;
  };

  struct TerrainEditPayload
  {
    uuids::uuid terrain;
    uint64_t strokeId = 0;
    TerrainEditKind kind = TerrainEditKind::brush;
    // brush only
    BrushOp brush;
    // redistance only
    SampleBox box;
    // setChunks only; a decoded air chunk stays a (non-null) air chunk.
    std::vector<SetChunkEntry> chunks;
    // remapMaterials only: the table and the palette the terrain takes.
    MaterialRemap remap = identityRemap();
    // brush: the hash of the palette the material was chosen from. remapMaterials: the hash of the palette the remap
    // was built for.
    uint64_t paletteHash = 0;
    std::vector<TerrainMaterial> palette;
  };

  // Fixed bytes per setChunks entry before its encoded bytes: 3 x int32, hash, size.
  inline constexpr size_t setChunkEntryHeaderBytes =
    3 * sizeof(int32_t) + sizeof(uint64_t) + sizeof(uint32_t);

  // paletteHash (paletteHash) names the palette the brush's material index was chosen from; the server refuses a
  // material-writing brush when it holds another.
  [[nodiscard]] net::Message packBrushEdit(const uuids::uuid& terrain, uint64_t strokeId, const BrushOp& op,
                                           uint64_t paletteHash);

  [[nodiscard]] net::Message packRedistanceEdit(const uuids::uuid& terrain, uint64_t strokeId, const SampleBox& box);

  // Throws std::length_error for more than maxTerrainChunksEntries entries.
  [[nodiscard]] net::Message packSetChunksEdit(const uuids::uuid& terrain, uint64_t strokeId,
                                               std::span<const SetChunkEntry> chunks);

  // Remaps every sample of the terrain on the server and gives it palette in the same step, for a palette removal or
  // move that keeps painted ground looking the same. fromPaletteHash (paletteHash) names the palette the remap was
  // built for; the server refuses the edit when it holds another. Throws std::length_error for a palette over
  // maxPaletteSize.
  [[nodiscard]] net::Message packRemapEdit(const uuids::uuid& terrain, uint64_t strokeId, const MaterialRemap& remap,
                                           uint64_t fromPaletteHash, const std::vector<TerrainMaterial>& palette);

  // nullopt for any malformed payload: wrong message type, truncated, nil uuid, an unknown kind, a brush a reader
  // cannot trust, an empty redistance box, a setChunks count of 0, above maxTerrainChunksEntries or one the remaining
  // bytes cannot hold, a coordinate beyond maxChunkCoord or repeated in one message, a size over maxEncodedChunkBytes,
  // bytes decodeChunk refuses (an empty entry included), a decoded chunk whose hash() differs from the entry's hash, a
  // remap isValidRemap refuses or the identity (an edit that can change nothing), a remap palette over maxPaletteSize,
  // or trailing bytes. Limits that depend on the volume (brush radius, box size, a valid palette) are the apply step's
  // to enforce.
  [[nodiscard]] std::optional<TerrainEditPayload> unpackTerrainEdit(const net::Message& message);
}

#endif //TERRAINEDIT_H
