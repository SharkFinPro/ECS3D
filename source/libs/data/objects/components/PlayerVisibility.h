#ifndef PLAYERVISIBILITY_H
#define PLAYERVISIBILITY_H

#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <optional>

namespace net {
  class Message;
  class MessageReader;
}

// Which views draw a component. It hides drawing only: every client still receives the object.
struct PlayerVisibility {
  // Player slots run to maxPlayerSlot, past the mask. A slot the mask has no bit for sees only what everyone sees.
  static constexpr int32_t maskSlots = 64;
  static constexpr uint64_t everyPlayer = ~uint64_t{0};

  // Not drawn for the player whose slot is on the nearest PlayerController at or above the object.
  bool hiddenFromOwnCamera = false;
  // Bit n lets player slot n see it.
  uint64_t visibleToPlayers = everyPlayer;

  bool operator==(const PlayerVisibility&) const = default;

  // No slot is a player the server has bound none to.
  [[nodiscard]] bool isVisibleTo(std::optional<int32_t> slot) const;

  void toJson(nlohmann::json& data) const;

  // A key the data lacks takes its value from `absent`. Throws RefusedPayload for a value of the wrong kind, `owner`
  // starting the message.
  [[nodiscard]] static PlayerVisibility fromJson(const char* owner, const nlohmann::json& data,
                                                 const PlayerVisibility& absent);

  void pack(net::Message& message) const;

  [[nodiscard]] static PlayerVisibility unpack(net::MessageReader& messageReader);
};

#endif //PLAYERVISIBILITY_H
