#include "PlayerVisibility.h"
#include "Component.h"
#include "ComponentFieldReader.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <string>

bool PlayerVisibility::isVisibleTo(const std::optional<int32_t> slot) const
{
  if (visibleToPlayers == everyPlayer)
  {
    return true;
  }

  return slot && *slot >= 0 && *slot < maskSlots && (visibleToPlayers >> *slot & 1u) != 0;
}

void PlayerVisibility::toJson(nlohmann::json& data) const
{
  data["hiddenFromOwnCamera"] = hiddenFromOwnCamera;
  data["visibleToPlayers"] = visibleToPlayers;
}

PlayerVisibility PlayerVisibility::fromJson(const char* owner, const nlohmann::json& data,
                                            const PlayerVisibility& absent)
{
  PlayerVisibility result = absent;
  result.hiddenFromOwnCamera =
    componentField::readBool(owner, data, "hiddenFromOwnCamera").value_or(absent.hiddenFromOwnCamera);

  if (const auto it = data.find("visibleToPlayers"); it != data.end())
  {
    // A non-negative number written in code is held as signed, one parsed from a file as unsigned.
    if (!it->is_number_unsigned() && !(it->is_number_integer() && it->get<int64_t>() >= 0))
    {
      throw RefusedPayload(std::string(owner) + ": visibleToPlayers is not a 64-bit mask");
    }

    result.visibleToPlayers = it->get<uint64_t>();
  }

  return result;
}

void PlayerVisibility::pack(net::Message& message) const
{
  message.write(hiddenFromOwnCamera);
  message.write(visibleToPlayers);
}

PlayerVisibility PlayerVisibility::unpack(net::MessageReader& messageReader)
{
  const auto hidden = messageReader.read<bool>();
  const auto players = messageReader.read<uint64_t>();

  return { hidden, players };
}
