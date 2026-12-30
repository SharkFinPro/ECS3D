#include "TransformWire.h"
#include "WireTypes.h"
#include <Protocol.h>
#include <cmath>

namespace transformWire {

namespace {
  constexpr uint8_t positionFlag = 1u << 0;
  constexpr uint8_t rotationFlag = 1u << 1;
  constexpr uint8_t scaleFlag = 1u << 2;
  constexpr uint8_t newCellFlag = 1u << 3;
  constexpr uint8_t exactFlag = 1u << 4;
  constexpr uint8_t allFlags = positionFlag | rotationFlag | scaleFlag | newCellFlag | exactFlag;

  constexpr double stepsPerUnit = 256.0;
  constexpr int cellShift = 16;
  constexpr int64_t cellSteps = int64_t{1} << cellShift;
  constexpr float positionLimit = 1073741824.0f;
  // The cell of a position at positionLimit.
  constexpr int32_t maxCell = 1 << 22;

  constexpr double stepsPerDegree = 65536.0 / 360.0;

  int64_t stepsOf(const float value)
  {
    return std::llround(static_cast<double>(value) * stepsPerUnit);
  }

  void packVarint(net::Message& message, uint32_t value)
  {
    while (value >= 0x80u)
    {
      message.write(static_cast<uint8_t>((value & 0x7Fu) | 0x80u));
      value >>= 7;
    }

    message.write(static_cast<uint8_t>(value));
  }

  uint32_t unpackVarint(net::MessageReader& reader)
  {
    uint32_t value = 0;
    for (int shift = 0; shift < 35; shift += 7)
    {
      const auto byte = reader.read<uint8_t>();
      const uint32_t bits = byte & 0x7Fu;
      if (shift == 28 && bits > 0x0Fu)
      {
        throw net::MessageError("StateDelta: a number overflows");
      }

      value |= bits << shift;
      if ((byte & 0x80u) == 0)
      {
        if (byte == 0 && shift > 0)
        {
          throw net::MessageError("StateDelta: an overlong number");
        }

        return value;
      }
    }

    throw net::MessageError("StateDelta: an overlong number");
  }

  // Zigzag, so that a cell just below zero is as short as one just above.
  void packCell(net::Message& message, const Cell& cell)
  {
    for (int axis = 0; axis < 3; ++axis)
    {
      const int32_t value = cell[axis];
      packVarint(message, (static_cast<uint32_t>(value) << 1) ^ static_cast<uint32_t>(value >> 31));
    }
  }

  Cell unpackCell(net::MessageReader& reader)
  {
    Cell cell(0);
    for (int axis = 0; axis < 3; ++axis)
    {
      const uint32_t raw = unpackVarint(reader);
      const auto value = static_cast<int32_t>((raw >> 1) ^ (0u - (raw & 1u)));
      if (value < -maxCell || value > maxCell)
      {
        throw net::MessageError("StateDelta: a cell is out of range");
      }

      cell[axis] = value;
    }

    return cell;
  }

  void packPosition(net::Message& message, const glm::vec3& position, const Cell& cell)
  {
    for (int axis = 0; axis < 3; ++axis)
    {
      message.write(static_cast<int16_t>(stepsOf(position[axis]) - cell[axis] * cellSteps));
    }
  }

  glm::vec3 unpackPosition(net::MessageReader& reader, const Cell& cell)
  {
    glm::vec3 position(0.0f);
    for (int axis = 0; axis < 3; ++axis)
    {
      const int64_t steps = cell[axis] * cellSteps + reader.read<int16_t>();
      position[axis] = static_cast<float>(static_cast<double>(steps) / stepsPerUnit);
    }

    return position;
  }

  void packRotation(net::Message& message, const glm::vec3& degrees)
  {
    for (int axis = 0; axis < 3; ++axis)
    {
      const double turn = std::remainder(static_cast<double>(degrees[axis]), 360.0);
      // Wraps, so that half a turn either way is one value.
      message.write(static_cast<uint16_t>(std::llround(turn * stepsPerDegree)));
    }
  }

  // In (-180, 180].
  glm::vec3 unpackRotation(net::MessageReader& reader)
  {
    glm::vec3 degrees(0.0f);
    for (int axis = 0; axis < 3; ++axis)
    {
      const auto raw = reader.read<uint16_t>();
      const int32_t steps = raw > 0x8000u ? static_cast<int32_t>(raw) - 0x10000 : static_cast<int32_t>(raw);
      degrees[axis] = static_cast<float>(steps / stepsPerDegree);
    }

    return degrees;
  }

  uint8_t flagsOf(const Entry& entry, const Cell& current)
  {
    if (entry.exact)
    {
      return exactFlag;
    }

    uint8_t flags = 0;
    if (entry.position)
    {
      flags |= positionFlag;
      if (cellOf(*entry.position) != current)
      {
        flags |= newCellFlag;
      }
    }

    if (entry.rotation)
    {
      flags |= rotationFlag;
    }

    if (entry.scale)
    {
      flags |= scaleFlag;
    }

    return flags;
  }

  void checkFlags(const uint8_t flags)
  {
    const bool unknown = (flags & ~allFlags) != 0;
    const bool mixedExact = (flags & exactFlag) != 0 && flags != exactFlag;
    const bool strayCell = (flags & newCellFlag) != 0 && (flags & positionFlag) == 0;

    if (flags == 0 || unknown || mixedExact || strayCell)
    {
      throw net::MessageError("StateDelta: an entry has bad flags");
    }
  }
}

bool fitsCells(const glm::vec3& position)
{
  return std::abs(position.x) < positionLimit && std::abs(position.y) < positionLimit &&
    std::abs(position.z) < positionLimit;
}

Cell cellOf(const glm::vec3& position)
{
  Cell cell(0);
  for (int axis = 0; axis < 3; ++axis)
  {
    cell[axis] = static_cast<int32_t>((stepsOf(position[axis]) + cellSteps / 2) >> cellShift);
  }

  return cell;
}

void packEntry(net::Message& message, const Entry& entry, Cell& current)
{
  const uint8_t flags = flagsOf(entry, current);
  message.write(flags);
  packVarint(message, entry.id);

  if (entry.exact)
  {
    message.write(*entry.position);
    message.write(*entry.rotation);
    message.write(*entry.scale);
    return;
  }

  if ((flags & newCellFlag) != 0)
  {
    current = cellOf(*entry.position);
    packCell(message, current);
  }

  if (entry.position)
  {
    packPosition(message, *entry.position, current);
  }

  if (entry.rotation)
  {
    packRotation(message, *entry.rotation);
  }

  if (entry.scale)
  {
    message.write(*entry.scale);
  }
}

Entry unpackEntry(net::MessageReader& reader, Cell& current)
{
  const auto flags = reader.read<uint8_t>();
  checkFlags(flags);

  Entry entry;
  entry.id = unpackVarint(reader);
  entry.exact = flags == exactFlag;

  if (entry.exact)
  {
    entry.position = reader.read<glm::vec3>();
    entry.rotation = reader.read<glm::vec3>();
    entry.scale = reader.read<glm::vec3>();
    return entry;
  }

  if ((flags & newCellFlag) != 0)
  {
    current = unpackCell(reader);
  }

  if ((flags & positionFlag) != 0)
  {
    entry.position = unpackPosition(reader, current);
  }

  if ((flags & rotationFlag) != 0)
  {
    entry.rotation = unpackRotation(reader);
  }

  if ((flags & scaleFlag) != 0)
  {
    entry.scale = reader.read<glm::vec3>();
  }

  return entry;
}

}
