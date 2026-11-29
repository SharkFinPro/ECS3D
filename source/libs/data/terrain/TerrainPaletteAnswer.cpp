#include "TerrainPaletteAnswer.h"
#include "TerrainAddition.h"
#include "TerrainPalette.h"
#include "WireTypes.h"
#include "assets/AssetRegistry.h"
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace terrain
{
  net::Message packPaletteAnswer(const PaletteAnswer& answer)
  {
    net::Message message(net::MessageType::terrainPaletteAnswer);
    message.write(answer.terrain).write(answer.fromHash).write(answer.toHash);
    message.write(static_cast<uint8_t>(answer.accepted ? 1 : 0));
    return message;
  }

  std::optional<PaletteAnswer> unpackPaletteAnswer(const net::Message& message)
  {
    if (message.getType() != net::MessageType::terrainPaletteAnswer)
    {
      return std::nullopt;
    }

    try
    {
      net::MessageReader reader(message);

      PaletteAnswer answer;
      answer.terrain = reader.read<uuids::uuid>();
      answer.fromHash = reader.read<uint64_t>();
      answer.toHash = reader.read<uint64_t>();
      const auto flag = reader.read<uint8_t>();

      if (answer.terrain.is_nil() || flag > 1 || reader.remaining() != 0)
      {
        return std::nullopt;
      }

      answer.accepted = flag == 1;
      return answer;
    }
    catch (const std::runtime_error&)
    {
      return std::nullopt;
    }
  }

  std::optional<PaletteAnswer> paletteReplacementOf(const nlohmann::json& asset, const AssetRegistry& registry,
                                                    const TerrainStore& store)
  {
    const auto description = parseAddedTerrain(asset);
    if (!description || store.description(description->uuid) == nullptr)
    {
      return std::nullopt;
    }

    const auto* owner = registry.getByUUID(description->uuid);
    if (owner == nullptr || owner->type != AssetType::Terrain)
    {
      return std::nullopt;
    }

    return PaletteAnswer{ description->uuid, addedTerrainFromPaletteHash(asset).value_or(0),
                          paletteHash(description->palette), false };
  }

  std::optional<PaletteAnswer> paletteRemapOf(const TerrainEditPayload& edit)
  {
    if (edit.kind != TerrainEditKind::remapMaterials)
    {
      return std::nullopt;
    }

    return PaletteAnswer{ edit.terrain, edit.paletteHash, paletteHash(edit.palette), false };
  }
}
