#include <gtest/gtest.h>

#include "TransformError.h"
#include "TransformWire.h"
#include "WireTruncation.h"
#include "WireTypes.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

namespace {
  using transformError::distanceBetween;
  using transformError::maxPositionError;
  using transformError::degreesBetween;
  using transformError::maxRotationError;
  using transformWire::Cell;
  using transformWire::Entry;

  constexpr float farthest = 1073741760.0f;

  Entry roundTrip(const Entry& entry)
  {
    net::Message message(net::MessageType::stateDelta);
    Cell writing(0);
    transformWire::packEntry(message, entry, writing);

    net::MessageReader reader(message);
    Cell reading(0);
    const auto result = transformWire::unpackEntry(reader, reading);
    EXPECT_EQ(reader.remaining(), 0u);
    EXPECT_EQ(reading, writing);

    return result;
  }

  std::size_t packedSize(const Entry& entry, Cell current = Cell(0))
  {
    net::Message message(net::MessageType::stateDelta);
    transformWire::packEntry(message, entry, current);

    return message.size();
  }

  Entry positioned(const glm::vec3& position, const uint32_t id = 1)
  {
    Entry entry;
    entry.id = id;
    entry.position = position;

    return entry;
  }

  void expectPositionKept(const glm::vec3& position)
  {
    ASSERT_TRUE(transformWire::fitsCells(position));
    const auto result = roundTrip(positioned(position));

    ASSERT_TRUE(result.position.has_value());
    EXPECT_LT(distanceBetween(*result.position, position), maxPositionError)
      << position.x << ' ' << position.y << ' ' << position.z;
  }

  glm::vec3 rotationAfterWire(const glm::vec3& rotation)
  {
    Entry entry;
    entry.rotation = rotation;

    return roundTrip(entry).rotation.value();
  }

  using Bytes = std::vector<uint8_t>;

  // The given bytes, followed by enough more that a bad entry is refused for what it says, not for running out.
  Entry unpackBytes(const Bytes& bytes)
  {
    net::Message message(net::MessageType::stateDelta);
    message.appendBytes(bytes);
    message.appendBytes(Bytes(64, 0));

    net::MessageReader reader(message);
    Cell cell(0);

    return transformWire::unpackEntry(reader, cell);
  }

  // Flags, id, then a position of x = 3 in the zero cell.
  const Bytes goodEntry = { 0x01, 1, 0, 3, 0, 0, 0, 0 };
}

TEST(TransformWire, PositionsStayWithinAMillimeterAtAnyDistance)
{
  std::mt19937 random(11);
  std::uniform_real_distribution<float> offset(-300.0f, 300.0f);

  for (const float distance : { 0.0f, 1.0e3f, 1.0e4f, 1.0e5f, 1.0e6f, -1.0e6f })
  {
    for (int i = 0; i < 500; ++i)
    {
      const float x = distance + offset(random);
      const float y = offset(random) - distance;
      const float z = distance + offset(random) * 0.001f;
      expectPositionKept({ x, y, z });
    }
  }

  expectPositionKept({ farthest, -farthest, farthest - 4096.0f });
}

TEST(TransformWire, PositionsAtCellBordersStayWithinAMillimeter)
{
  for (const float border : { -384.0f, -128.0f, 128.0f, 384.0f })
  {
    for (const float nudge : { -0.01f, -1.0f / 512.0f, -0.0001f, 0.0f, 0.0001f, 1.0f / 512.0f, 0.01f })
    {
      expectPositionKept({ border + nudge, -border - nudge, border });
    }

    expectPositionKept({ std::nextafter(border, -1.0e9f), std::nextafter(border, 1.0e9f), border });
  }
}

TEST(TransformWire, OnlyPositionsBelowTheLimitFitCells)
{
  EXPECT_TRUE(transformWire::fitsCells({ farthest, -farthest, 0.0f }));
  EXPECT_FALSE(transformWire::fitsCells({ 1073741824.0f, 0.0f, 0.0f }));
  EXPECT_FALSE(transformWire::fitsCells({ 0.0f, -1073741824.0f, 0.0f }));
  EXPECT_FALSE(transformWire::fitsCells({ 0.0f, 0.0f, 3.0e38f }));
}

TEST(TransformWire, RotationsStayWithinATenthOfADegree)
{
  std::mt19937 random(5);
  std::uniform_real_distribution<float> angle(-720.0f, 720.0f);
  std::vector<glm::vec3> rotations = {
    { 3600.5f, -725.0f, 1.0f }, { 12.3f, 90.0f, 45.6f }, { -12.3f, -90.0f, 45.6f }, { 33.3f, 89.999f, -77.7f },
    { 179.999f, -179.999f, 180.001f }, { 36000.25f, 0.0f, -36000.25f }
  };

  for (int i = 0; i < 2000; ++i)
  {
    const float x = angle(random);
    const float y = angle(random);
    const float z = angle(random);
    rotations.emplace_back(x, y, z);
  }

  for (const auto& rotation : rotations)
  {
    const auto result = rotationAfterWire(rotation);

    EXPECT_LT(degreesBetween(result, rotation), maxRotationError)
      << rotation.x << ' ' << rotation.y << ' ' << rotation.z;
    EXPECT_GT(std::min({ result.x, result.y, result.z }), -180.0f);
    EXPECT_LE(std::max({ result.x, result.y, result.z }), 180.0f);
  }
}

TEST(TransformWire, EighthTurnsComeBackExactly)
{
  for (int eighth = -20; eighth <= 20; ++eighth)
  {
    const auto degrees = static_cast<float>(eighth * 45);
    auto wrapped = static_cast<float>(((eighth % 8 + 8) % 8) * 45);
    wrapped = wrapped > 180.0f ? wrapped - 360.0f : wrapped;

    EXPECT_EQ(rotationAfterWire(glm::vec3(degrees)), glm::vec3(wrapped)) << degrees;
  }

  EXPECT_EQ(rotationAfterWire({ 180.0f, -180.0f, 540.0f }), glm::vec3(180.0f));
}

TEST(TransformWire, EntriesAreSmall)
{
  auto entry = positioned({ 10.0f, -20.0f, 30.0f }, 16383);
  EXPECT_EQ(packedSize(entry), 9u);

  entry.rotation = glm::vec3(1.0f, 2.0f, 3.0f);
  EXPECT_EQ(packedSize(entry), 15u);

  entry.id = 127;
  EXPECT_EQ(packedSize(entry), 14u);

  // A new cell adds a byte per axis near the origin and two farther out.
  entry.position = glm::vec3(300.0f, -300.0f, 0.0f);
  EXPECT_EQ(packedSize(entry), 17u);
  EXPECT_EQ(packedSize(entry, transformWire::cellOf(*entry.position)), 14u);
  entry.position = glm::vec3(100000.0f);
  EXPECT_EQ(packedSize(entry), 20u);
}

TEST(TransformWire, TheExtremeIdAndCellsMakeTheRoundTrip)
{
  const auto entry = positioned({ farthest, -farthest, 0.0f }, 0xFFFFFFFFu);
  const auto result = roundTrip(entry);

  EXPECT_EQ(result.id, 0xFFFFFFFFu);
  ASSERT_TRUE(result.position.has_value());
  EXPECT_LT(distanceBetween(*result.position, *entry.position), maxPositionError);
  EXPECT_FALSE(result.rotation.has_value());
  EXPECT_FALSE(result.scale.has_value());
}

TEST(TransformWire, ACellChangeAndAReturnToTheFirstCellDecode)
{
  const std::vector<glm::vec3> positions = { { 1000.0f, 0.0f, 0.0f }, { 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f } };
  net::Message message(net::MessageType::stateDelta);
  Cell writing(0);
  for (const auto& position : positions)
  {
    transformWire::packEntry(message, positioned(position), writing);
  }

  // Two of the three name a cell.
  EXPECT_EQ(message.size(), 3 * 8 + 2 * 3u);

  net::MessageReader reader(message);
  Cell reading(0);
  for (const auto& position : positions)
  {
    EXPECT_EQ(transformWire::unpackEntry(reader, reading).position, position);
  }
}

TEST(TransformWire, MalformedEntriesAreRefused)
{
  // Flags, id, then what the flags name. Flag bits: 1 position, 2 rotation, 4 scale, 8 new cell, 16 exact.
  const std::vector<std::pair<const char*, Bytes>> bad = {
    { "unknown flag", { 0x21, 1 } },
    { "no flags", { 0x00, 1 } },
    { "cell without position", { 0x0A, 1 } },
    { "exact with another", { 0x11, 1 } },
    { "overlong id", { 0x01, 0x81, 0x00 } },
    { "id of six bytes", { 0x01, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 } },
    { "id overflow", { 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x10 } },
    // Zigzag 2^23 + 2 is cell 2^22 + 1, and 2^23 + 1 is cell -(2^22 + 1).
    { "cell too high", { 0x09, 1, 0x82, 0x80, 0x80, 0x04 } },
    { "cell too low", { 0x09, 1, 0x00, 0x81, 0x80, 0x80, 0x04 } }
  };

  for (const auto& [name, bytes] : bad)
  {
    EXPECT_THROW(static_cast<void>(unpackBytes(bytes)), net::MessageError) << name;
  }

  // The same helper with a good entry is accepted.
  EXPECT_EQ(unpackBytes(goodEntry).position, glm::vec3(3.0f, 0.0f, 0.0f));
}

TEST(TransformWire, EveryPrefixOfACompactEntryIsRefused)
{
  auto entry = positioned({ 100000.0f, -5.0f, 7.0f }, 300);
  entry.rotation = glm::vec3(10.0f);
  entry.scale = glm::vec3(2.0f);
  net::Message message(net::MessageType::stateDelta);
  Cell cell(0);
  transformWire::packEntry(message, entry, cell);

  wiretest::forEachProperPrefix(message, [](const net::Message& prefix, std::size_t) {
    net::MessageReader reader(prefix);
    Cell reading(0);
    EXPECT_THROW(static_cast<void>(transformWire::unpackEntry(reader, reading)), net::MessageError);
  });
}
