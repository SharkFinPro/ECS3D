#include <gtest/gtest.h>

#include <BadMessageLimiter.h>
#include <ResyncThrottle.h>
#include <ServerPolicy.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
  using namespace std::chrono_literals;

  constexpr BadMessageLimiter::TimePoint start{ std::chrono::hours(1) };

  struct Flood {
    std::vector<std::string> lines;
    int disconnects = 0;
  };

  void feed(BadMessageLimiter& limiter, Flood& flood, const int32_t connId, const BadMessageSeverity severity,
            const BadMessageLimiter::TimePoint now)
  {
    const auto verdict = limiter.report(connId, "no such object", severity, now);
    flood.lines.insert(flood.lines.end(), verdict.lines.begin(), verdict.lines.end());
    flood.disconnects += verdict.disconnect ? 1 : 0;
  }

  bool mentions(const std::string& line, const std::string& text)
  {
    return line.find(text) != std::string::npos;
  }
}

TEST(BadMessageLimiter, ALongFloodOfRefusalsWritesAFewNamedLinesAndNeverDisconnects)
{
  BadMessageLimiter limiter;
  Flood flood;

  // Ten minutes of refusals, one every 6 ms.
  for (int i = 0; i < 100000; ++i)
  {
    feed(limiter, flood, 3, BadMessageSeverity::refusal, start + i * 6ms);
  }

  EXPECT_EQ(flood.disconnects, 0);
  EXPECT_FALSE(limiter.isCutOff(3));
  EXPECT_GT(flood.lines.size(), static_cast<std::size_t>(BadMessageLimiter::fullLinesPerConnection));
  EXPECT_LT(flood.lines.size(), 20u);
  for (const auto& line : flood.lines)
  {
    EXPECT_TRUE(mentions(line, "connection 3")) << line;
    EXPECT_TRUE(mentions(line, "no such object")) << line;
  }
}

TEST(BadMessageLimiter, AFloodOfOffensesDisconnectsOnceAndThenSaysNothing)
{
  BadMessageLimiter limiter;
  Flood flood;

  for (int i = 0; i < 500; ++i)
  {
    feed(limiter, flood, 3, BadMessageSeverity::offense, start);
  }
  EXPECT_EQ(flood.disconnects, 0);

  for (int i = 0; i < 100000; ++i)
  {
    feed(limiter, flood, 3, BadMessageSeverity::offense, start);
  }

  EXPECT_EQ(flood.disconnects, 1);
  EXPECT_TRUE(limiter.isCutOff(3));
  ASSERT_EQ(flood.lines.size(), static_cast<std::size_t>(BadMessageLimiter::fullLinesPerConnection) + 1);
  EXPECT_TRUE(mentions(flood.lines.back(), "Disconnecting connection 3"));
  EXPECT_TRUE(mentions(flood.lines.back(), "no such object"));
  EXPECT_TRUE(limiter.forget(3, start).empty());
  EXPECT_FALSE(limiter.isCutOff(3));
}

TEST(BadMessageLimiter, ADisconnectIsNamedAfterTheSharedCapIsUsedUp)
{
  BadMessageLimiter limiter;
  Flood flood;

  for (int32_t connId = 0; connId < 100; ++connId)
  {
    feed(limiter, flood, connId, BadMessageSeverity::refusal, start);
  }
  ASSERT_EQ(flood.lines.size(), static_cast<std::size_t>(BadMessageLimiter::linesPerWindow));

  for (int i = 0; i < 501; ++i)
  {
    feed(limiter, flood, 200, BadMessageSeverity::offense, start);
  }

  EXPECT_EQ(flood.disconnects, 1);
  ASSERT_EQ(flood.lines.size(), static_cast<std::size_t>(BadMessageLimiter::linesPerWindow) + 1);
  EXPECT_TRUE(mentions(flood.lines.back(), "Disconnecting connection 200")) << flood.lines.back();
}

TEST(BadMessageLimiter, DisconnectLinesHaveTheirOwnCapAndTheRestAreCounted)
{
  BadMessageLimiter limiter;
  Flood flood;
  constexpr int32_t dropped = BadMessageLimiter::disconnectLinesPerWindow + 3;

  for (int32_t connId = 0; connId < dropped; ++connId)
  {
    for (int i = 0; i < 501; ++i)
    {
      feed(limiter, flood, connId, BadMessageSeverity::offense, start);
    }
  }
  const auto named = std::ranges::count_if(flood.lines,
    [](const std::string& line) { return mentions(line, "Disconnecting"); });
  EXPECT_EQ(flood.disconnects, dropped);
  EXPECT_EQ(named, BadMessageLimiter::disconnectLinesPerWindow);

  flood.lines.clear();
  feed(limiter, flood, 1000, BadMessageSeverity::refusal, start + 61s);

  EXPECT_TRUE(std::ranges::any_of(flood.lines,
    [](const std::string& line) { return mentions(line, "3 more connection(s) were disconnected"); }));
}

TEST(ExceptionSeverity, OnlyAnUnreadablePayloadIsAnOffense)
{
  net::Message message(net::MessageType::statsSubscribe);
  net::MessageReader reader(message);

  try
  {
    static_cast<void>(reader.read<uint32_t>());
    FAIL() << "an empty payload was read";
  }
  catch (const std::exception& e)
  {
    EXPECT_EQ(exceptionSeverity(e), BadMessageSeverity::offense);
  }

  EXPECT_EQ(exceptionSeverity(std::runtime_error("snapshot failed")), BadMessageSeverity::refusal);
}

TEST(ConnectionLineBudget, AConnectionGetsAFewLinesUntilItIsForgotten)
{
  ConnectionLineBudget budget;

  for (int i = 0; i < ConnectionLineBudget::linesPerConnection; ++i)
  {
    EXPECT_TRUE(budget.take(1));
  }
  EXPECT_FALSE(budget.take(1));
  EXPECT_TRUE(budget.take(2));

  budget.forget(1);
  EXPECT_TRUE(budget.take(1));
}

TEST(BadMessageLimiter, OffensesOlderThanAMinuteNoLongerCount)
{
  BadMessageLimiter limiter;
  Flood flood;

  for (int i = 0; i < 5000; ++i)
  {
    feed(limiter, flood, 3, BadMessageSeverity::offense, start + i * 150ms);
  }

  EXPECT_EQ(flood.disconnects, 0);
}

TEST(BadMessageLimiter, ADroppedConnectionWritesItsPendingCount)
{
  BadMessageLimiter limiter;
  Flood flood;

  for (int i = 0; i < 12; ++i)
  {
    feed(limiter, flood, 4, BadMessageSeverity::refusal, start);
  }

  const auto lines = limiter.forget(4, start + 1s);

  ASSERT_EQ(lines.size(), 1u);
  EXPECT_TRUE(mentions(lines[0], "7 more bad message(s) from connection 4")) << lines[0];
  EXPECT_TRUE(limiter.forget(4, start + 1s).empty());
}

TEST(BadMessageLimiter, ReconnectingDoesNotBuyMoreLines)
{
  BadMessageLimiter limiter;
  Flood flood;

  for (int32_t connId = 0; connId < 1000; ++connId)
  {
    for (int i = 0; i < 10; ++i)
    {
      feed(limiter, flood, connId, BadMessageSeverity::refusal, start);
    }
    const auto owed = limiter.forget(connId, start);
    flood.lines.insert(flood.lines.end(), owed.begin(), owed.end());
  }

  EXPECT_EQ(flood.lines.size(), static_cast<std::size_t>(BadMessageLimiter::linesPerWindow));

  feed(limiter, flood, 2000, BadMessageSeverity::refusal, start + 61s);

  ASSERT_EQ(flood.lines.size(), static_cast<std::size_t>(BadMessageLimiter::linesPerWindow) + 2);
  EXPECT_TRUE(mentions(flood.lines[BadMessageLimiter::linesPerWindow], "9900 bad message(s) were left out"))
    << flood.lines[BadMessageLimiter::linesPerWindow];
  EXPECT_TRUE(mentions(flood.lines.back(), "connection 2000"));
}

TEST(BadMessageLimiter, AQuietConnectionIsUntouchedWhileAnotherFloods)
{
  BadMessageLimiter limiter;
  Flood flood;
  Flood quiet;

  for (int i = 0; i < 100000; ++i)
  {
    feed(limiter, flood, 1, BadMessageSeverity::offense, start);
  }
  feed(limiter, quiet, 2, BadMessageSeverity::offense, start);

  EXPECT_EQ(flood.disconnects, 1);
  EXPECT_EQ(quiet.disconnects, 0);
  EXPECT_FALSE(limiter.isCutOff(2));
  ASSERT_EQ(quiet.lines.size(), 1u);
  EXPECT_TRUE(mentions(quiet.lines[0], "connection 2"));
}

TEST(BadMessageLimiter, ALongReasonIsCutShortAndKeptToOneLine)
{
  BadMessageLimiter limiter;

  const auto verdict = limiter.report(1, "a\nb" + std::string(10000, 'x'), BadMessageSeverity::refusal, start);

  ASSERT_EQ(verdict.lines.size(), 1u);
  EXPECT_TRUE(mentions(verdict.lines[0], "a?bx"));
  EXPECT_LT(verdict.lines[0].size(), BadMessageLimiter::maxReasonLength + 100);
}

TEST(ResyncThrottle, AResyncOverTheLimitIsOwedAndSentOnce)
{
  ResyncThrottle throttle;

  for (int i = 0; i < ResyncThrottle::resyncsPerWindow; ++i)
  {
    EXPECT_TRUE(throttle.request(start));
  }
  EXPECT_FALSE(throttle.takeOwed(start + ResyncThrottle::window));

  EXPECT_FALSE(throttle.request(start + 1s));
  EXPECT_FALSE(throttle.request(start + 2s));
  EXPECT_FALSE(throttle.takeOwed(start + 3s));

  EXPECT_TRUE(throttle.takeOwed(start + ResyncThrottle::window));
  EXPECT_FALSE(throttle.takeOwed(start + 2 * ResyncThrottle::window));
}

TEST(RefusalSeverity, OnlyAMalformedEditCountsTowardDisconnect)
{
  using replication::ComponentEditResult;
  using replication::SceneEditResult;

  EXPECT_EQ(sceneEditRefusalSeverity(SceneEditResult::malformedEdit), BadMessageSeverity::offense);
  EXPECT_EQ(componentEditRefusalSeverity(ComponentEditResult::malformedPayload), BadMessageSeverity::offense);

  for (const auto result : { SceneEditResult::unknownObject, SceneEditResult::unknownComponent,
                             SceneEditResult::unknownAsset, SceneEditResult::rejected, SceneEditResult::failed })
  {
    EXPECT_EQ(sceneEditRefusalSeverity(result), BadMessageSeverity::refusal);
  }

  for (const auto result : { ComponentEditResult::unknownObject, ComponentEditResult::unknownComponent,
                             ComponentEditResult::partiallyApplied })
  {
    EXPECT_EQ(componentEditRefusalSeverity(result), BadMessageSeverity::refusal);
  }
}
