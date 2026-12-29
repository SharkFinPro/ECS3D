#include <gtest/gtest.h>

#include "ScriptFaultFeed.h"
#include "ServerPolicy.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  const auto owner = uuids::uuid::from_string("11111111-2222-3333-4444-555555555555").value();

  struct Sent {
    std::vector<int32_t> connections;
    ScriptFaultReport report;
  };

  // Connection 1 is the editor of an edit-mode server; the others are players.
  struct Recorder {
    std::vector<Sent> sent;
    ScriptFaultFeed feed;
    std::chrono::steady_clock::time_point now;

    auto send()
    {
      return [this](const std::vector<int32_t>& connections, const net::Message& message)
      {
        sent.push_back({ connections, replication::readScriptFaults(message) });
      };
    }

    void publish(const std::vector<ScriptFault>& faults, const std::vector<int32_t>& connections = { 1, 2 })
    {
      now += ScriptFaultFeed::minInterval;
      feed.publish(faults, now, connections, mayRead, send());
    }

    static bool mayRead(const int32_t connId)
    {
      return mayReadScriptFaultText(true, connId == 1);
    }
  };

  ScriptFault fault(const std::string& className)
  {
    return { owner, className, "start", "Exception: secret" };
  }
}

TEST(ScriptFaultFeed, OnlyAnEditorOfAnEditServerReadsTheText)
{
  EXPECT_TRUE(mayReadScriptFaultText(true, true));
  EXPECT_FALSE(mayReadScriptFaultText(true, false));
  EXPECT_FALSE(mayReadScriptFaultText(false, true));
}

TEST(ScriptFaultFeed, PlayersGetTheListWithoutExceptionText)
{
  Recorder recorder;

  recorder.publish({ fault("A") });

  ASSERT_EQ(recorder.sent.size(), 2u);
  EXPECT_EQ(recorder.sent[0].connections, std::vector<int32_t>{ 1 });
  EXPECT_EQ(recorder.sent[0].report.faults.at(0).message, "Exception: secret");
  EXPECT_EQ(recorder.sent[1].connections, std::vector<int32_t>{ 2 });
  EXPECT_EQ(recorder.sent[1].report.faults.at(0).className, "A");
  EXPECT_TRUE(recorder.sent[1].report.faults.at(0).method.empty());
  EXPECT_TRUE(recorder.sent[1].report.faults.at(0).message.empty());
}

TEST(ScriptFaultFeed, SendsOnChangeOnlyIncludingTheEmptyList)
{
  Recorder recorder;

  recorder.publish({}, { 1 });
  EXPECT_TRUE(recorder.sent.empty());

  recorder.publish({ fault("A") }, { 1 });
  recorder.publish({ fault("A") }, { 1 });
  EXPECT_EQ(recorder.sent.size(), 1u);

  recorder.publish({}, { 1 });
  ASSERT_EQ(recorder.sent.size(), 2u);
  EXPECT_EQ(recorder.sent[1].report.total, 0u);
}

TEST(ScriptFaultFeed, AChangeInTheTotalBeyondTheListedOnesIsSent)
{
  Recorder recorder;
  std::vector<ScriptFault> faults(replication::maxScriptFaults + 1, fault("A"));
  recorder.publish(faults, { 1 });

  faults.push_back(fault("B"));
  recorder.publish(faults, { 1 });

  ASSERT_EQ(recorder.sent.size(), 2u);
  EXPECT_EQ(recorder.sent[1].report.total, replication::maxScriptFaults + 2);
}

TEST(ScriptFaultFeed, ChangesWithinTheIntervalWaitAndTheLastOneIsSent)
{
  Recorder recorder;
  recorder.publish({ fault("A") }, { 1 });
  const auto soon = recorder.now + ScriptFaultFeed::minInterval / 2;

  recorder.feed.publish({ fault("B") }, soon, { 1 }, Recorder::mayRead, recorder.send());
  recorder.feed.publish({ fault("C") }, soon, { 1 }, Recorder::mayRead, recorder.send());
  EXPECT_EQ(recorder.sent.size(), 1u);

  recorder.publish({ fault("C") }, { 1 });

  ASSERT_EQ(recorder.sent.size(), 2u);
  EXPECT_EQ(recorder.sent[1].report.faults.at(0).className, "C");
}

TEST(ScriptFaultFeed, AJoinerIsSentTheCurrentListAlone)
{
  Recorder recorder;
  recorder.feed.greet(3, Recorder::mayRead, recorder.send());
  EXPECT_TRUE(recorder.sent.empty());

  recorder.publish({ fault("A") }, { 1 });
  recorder.feed.greet(3, Recorder::mayRead, recorder.send());

  ASSERT_EQ(recorder.sent.size(), 2u);
  EXPECT_EQ(recorder.sent[1].connections, std::vector<int32_t>{ 3 });
  EXPECT_EQ(recorder.sent[1].report.faults.at(0).className, "A");
  EXPECT_TRUE(recorder.sent[1].report.faults.at(0).message.empty());
}

TEST(ScriptFaultFeed, AJoinerBetweenAChangeAndItsSendEndsUpWithTheSameListAsTheRest)
{
  Recorder recorder;
  recorder.publish({ fault("A") }, { 1 });

  // A second fault is waiting out the interval when the view joins, and is gone again before it is sent.
  recorder.feed.publish({ fault("A"), fault("B") }, recorder.now, { 1 }, Recorder::mayRead, recorder.send());
  recorder.feed.greet(3, Recorder::mayRead, recorder.send());
  recorder.publish({ fault("A") }, { 1, 3 });

  ASSERT_EQ(recorder.sent.size(), 2u);
  EXPECT_EQ(recorder.sent[1].report.total, 1u);
}
