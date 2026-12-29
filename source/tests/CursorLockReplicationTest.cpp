#include <gtest/gtest.h>

#include "CursorLockReplication.h"

#include <Protocol.h>

#include <cstdint>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace {
  net::Message withPayload(const std::span<const uint8_t> bytes)
  {
    return { net::MessageType::cursorLock, bytes };
  }

  std::vector<std::pair<int32_t, bool>> told(CursorLockRoster& roster, const std::vector<int32_t>& connections,
                                             const std::set<int32_t>& wanting)
  {
    std::vector<std::pair<int32_t, bool>> result;
    for (const auto& [connId, locked] : roster.update(connections,
                                                      [&wanting](const int32_t id) { return wanting.contains(id); }))
    {
      result.emplace_back(connId, locked);
    }

    return result;
  }
}

TEST(CursorLockReplication, BothStatesRoundTrip)
{
  const auto locked = replication::buildCursorLock(true);
  EXPECT_EQ(locked.getType(), net::MessageType::cursorLock);
  EXPECT_TRUE(replication::readCursorLock(locked));
  EXPECT_FALSE(replication::readCursorLock(replication::buildCursorLock(false)));
}

TEST(CursorLockReplication, AMalformedPayloadIsRefused)
{
  const std::vector<uint8_t> tooLong{ 1, 0 };
  const std::vector<uint8_t> unknownValue{ 2 };

  EXPECT_THROW((void)replication::readCursorLock(withPayload({})), net::MessageError);
  EXPECT_THROW((void)replication::readCursorLock(withPayload(tooLong)), net::MessageError);
  EXPECT_THROW((void)replication::readCursorLock(withPayload(unknownValue)), net::MessageError);
}

TEST(CursorLockRoster, AConnectionIsToldOnlyWhenItsStateChanges)
{
  using Told = std::vector<std::pair<int32_t, bool>>;
  CursorLockRoster roster;

  EXPECT_EQ(told(roster, { 1, 2 }, {}), Told{});
  EXPECT_EQ(told(roster, { 1, 2 }, { 2 }), (Told{ { 2, true } }));
  EXPECT_EQ(told(roster, { 1, 2 }, { 2 }), Told{});
  EXPECT_EQ(told(roster, { 1, 2 }, { 1 }), (Told{ { 1, true }, { 2, false } }));
}

TEST(CursorLockRoster, AForgottenConnectionStartsOutUnlockedAgain)
{
  using Told = std::vector<std::pair<int32_t, bool>>;
  CursorLockRoster roster;
  ASSERT_EQ(told(roster, { 1 }, { 1 }), (Told{ { 1, true } }));

  roster.forget(1);

  EXPECT_EQ(told(roster, { 1 }, { 1 }), (Told{ { 1, true } }));
}
