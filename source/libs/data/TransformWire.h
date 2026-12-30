#ifndef TRANSFORMWIRE_H
#define TRANSFORMWIRE_H

#include <glm/ext/vector_int3.hpp>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace net {
  class Message;
  class MessageReader;
}

// How one stateDelta entry is encoded: flags, the object's short id, then the parts present. Nothing refers to an
// earlier message. Positions go in steps of 1/256 unit, as offsets within cells 256 units wide that consecutive
// entries of one message share, and each Euler angle goes as 16 bits of a turn.
namespace transformWire {

using Cell = glm::ivec3;

struct Entry {
  uint32_t id = 0;
  std::optional<glm::vec3> position;
  std::optional<glm::vec3> rotation;
  std::optional<glm::vec3> scale;
  // All three parts, as raw floats.
  bool exact = false;
};

// Flags, id, cell, position, rotation and scale, each at its longest.
inline constexpr std::size_t maxEntryBytes = 1 + 5 + 3 * 5 + 6 + 6 + 12;

// Whether a position can be encoded in a cell. An entry with any other position has to be exact.
[[nodiscard]] bool fitsCells(const glm::vec3& position);

// Only for a position that fitsCells.
[[nodiscard]] Cell cellOf(const glm::vec3& position);

// current is the message's cell, zero before its first entry. An exact entry needs all three parts, any other at
// least one, with a position that fitsCells.
void packEntry(net::Message& message, const Entry& entry, Cell& current);

// Throws net::MessageError on a malformed or truncated entry.
[[nodiscard]] Entry unpackEntry(net::MessageReader& reader, Cell& current);

}

#endif //TRANSFORMWIRE_H
