#ifndef TERRAINPALETTEANSWER_H
#define TERRAINPALETTEANSWER_H

#include "TerrainEdit.h"
#include <Protocol.h>
#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <optional>
#include <uuid.h>

class AssetRegistry;

namespace terrain
{
  class TerrainStore;

  // The server's answer to one terrain palette edit: an addAsset that replaces a held terrain's palette, or a
  // remapMaterials edit. fromHash is the palette hash the edit named, toHash the hash of the palette it carried.
  struct PaletteAnswer
  {
    uuids::uuid terrain;
    uint64_t fromHash = 0;
    uint64_t toHash = 0;
    bool accepted = false;
  };

  [[nodiscard]] net::Message packPaletteAnswer(const PaletteAnswer& answer);

  // nullopt for the wrong message type, a truncated or over-long payload, a nil uuid or a flag other than 0 or 1.
  [[nodiscard]] std::optional<PaletteAnswer> unpackPaletteAnswer(const net::Message& message);

  // The answer an addAsset deserves, with accepted unset, when it is a palette replacement of a terrain the registry
  // and the store both hold. Empty for any other asset.
  [[nodiscard]] std::optional<PaletteAnswer> paletteReplacementOf(const nlohmann::json& asset,
                                                                  const AssetRegistry& registry,
                                                                  const TerrainStore& store);

  // The answer a remapMaterials edit deserves, with accepted unset. Empty for any other kind.
  [[nodiscard]] std::optional<PaletteAnswer> paletteRemapOf(const TerrainEditPayload& edit);
}

#endif //TERRAINPALETTEANSWER_H
