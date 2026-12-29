#include <gtest/gtest.h>

#include "ScriptFaultWire.h"
#include "WireTypes.h"

#include <cstdint>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  const auto objectUUID = uuids::uuid::from_string("11111111-2222-3333-4444-555555555555").value();
  const auto sceneUUID = uuids::uuid::from_string("66666666-7777-8888-9999-aaaaaaaaaaaa").value();

  ScriptFault playerFault()
  {
    return { objectUUID, "PlayerScript", "fixedUpdate", "InvalidOperationException: boom" };
  }

  // A list with one entry written field by field, so a test can put anything in it.
  net::Message rawList(const uint32_t total, const uint32_t count, const uuids::uuid& owner,
                       const std::string& className, const std::string& method, const std::string& text)
  {
    net::Message message(net::MessageType::scriptFaults);
    message.write(total);
    message.write(count);
    message.write(owner);
    message.writeString(className);
    message.writeString(method);
    message.writeString(text);
    return message;
  }
}

TEST(ScriptFaultWire, AListRoundTrips)
{
  const std::vector<ScriptFault> faults{ playerFault(), { sceneUUID, "DayNight", "start", "Exception: no" } };

  const auto report = replication::readScriptFaults(replication::buildScriptFaults(faults, true));

  EXPECT_EQ(report.total, 2u);
  EXPECT_EQ(report.faults, faults);
}

TEST(ScriptFaultWire, WithoutTextOnlyTheOwnerAndClassCross)
{
  const auto message = replication::buildScriptFaults({ playerFault() }, false);
  const auto report = replication::readScriptFaults(message);

  ASSERT_EQ(report.faults.size(), 1u);
  EXPECT_EQ(report.faults[0].owner, objectUUID);
  EXPECT_EQ(report.faults[0].className, "PlayerScript");
  EXPECT_TRUE(report.faults[0].method.empty());
  EXPECT_TRUE(report.faults[0].message.empty());

  const std::string bytes(message.bytes().begin(), message.bytes().end());
  EXPECT_EQ(bytes.find("boom"), std::string::npos);
  EXPECT_NE(bytes.find("PlayerScript"), std::string::npos);
}

TEST(ScriptFaultWire, TheListAndItsStringsAreBounded)
{
  auto fault = playerFault();
  fault.className = std::string(1000, 'c');
  fault.method = std::string(1000, 'm');
  fault.message = std::string(1000, 'x');
  const std::vector<ScriptFault> faults(replication::maxScriptFaults + 6, fault);

  const auto report = replication::readScriptFaults(replication::buildScriptFaults(faults, true));

  EXPECT_EQ(report.total, replication::maxScriptFaults + 6);
  ASSERT_EQ(report.faults.size(), replication::maxScriptFaults);
  EXPECT_EQ(report.faults[0].className.size(), replication::maxFaultClassNameBytes);
  EXPECT_EQ(report.faults[0].method.size(), replication::maxFaultMethodBytes);
  EXPECT_EQ(report.faults[0].message.size(), replication::maxFaultMessageBytes);
}

TEST(ScriptFaultWire, BoundedTextKeepsTheFirstLineAndWholeCharacters)
{
  EXPECT_EQ(replication::boundedFaultText("first\r\nsecond", 100), "first");
  EXPECT_EQ(replication::boundedFaultText("first\nsecond", 100), "first");

  // U+20AC is three bytes, so a limit inside it drops the whole character.
  const std::string euro = "ab\xE2\x82\xAC";
  EXPECT_EQ(replication::boundedFaultText(euro, 3), "ab");
  EXPECT_EQ(replication::boundedFaultText(euro, 4), "ab");
  EXPECT_EQ(replication::boundedFaultText(euro, 5), euro);
}

TEST(ScriptFaultWire, MalformedListsAreRefused)
{
  const auto good = rawList(1, 1, objectUUID, "A", "start", "no");
  ASSERT_EQ(replication::readScriptFaults(good).faults.size(), 1u);

  const auto refused = [](const net::Message& message)
  {
    EXPECT_THROW(static_cast<void>(replication::readScriptFaults(message)), net::MessageError);
  };

  refused(rawList(0, 1, objectUUID, "A", "", ""));
  refused(rawList(5, 5, objectUUID, "A", "", ""));
  refused(rawList(100, replication::maxScriptFaults + 1, objectUUID, "A", "", ""));
  refused(rawList(1, 1, uuids::uuid{}, "A", "", ""));
  refused(rawList(1, 1, objectUUID, "", "", ""));
  refused(rawList(1, 1, objectUUID, std::string(replication::maxFaultClassNameBytes + 1, 'c'), "", ""));
  refused(rawList(1, 1, objectUUID, "A", std::string(replication::maxFaultMethodBytes + 1, 'm'), ""));
  refused(rawList(1, 1, objectUUID, "A", "", std::string(replication::maxFaultMessageBytes + 1, 'x')));

  auto trailing = good;
  trailing.write(uint8_t{ 0 });
  refused(trailing);

  const auto whole = good.bytes();
  refused(net::Message(net::MessageType::scriptFaults, whole.first(whole.size() - 1)));
}
