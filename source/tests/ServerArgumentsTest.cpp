#include <gtest/gtest.h>

#include "CommandLineSplit.h"
#include "Protocol.h"
#include "PortFile.h"
#include "ServerArguments.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace {
  using Tokens = std::vector<std::string>;
}

TEST(ServerArguments, PortArgumentSplitsIntoFlagAndValue)
{
  EXPECT_EQ(net::splitArguments("--edit" + net::serverPortArgument(3300)), (Tokens{ "--edit", "--port", "3300" }));
}

TEST(ServerArguments, DefaultPortIsForwardedLikeAnyOther)
{
  EXPECT_EQ(net::splitArguments(net::serverPortArgument(net::defaultPort)), (Tokens{ "--port", "3000" }));
}

TEST(ServerArguments, PortArgumentKeepsTheTokenLastArgumentLast)
{
  const std::string arguments = "--edit --ephemeral" + net::serverPortArgument(3100) + " --token abc";

  EXPECT_EQ(net::splitArguments(arguments), (Tokens{ "--edit", "--ephemeral", "--port", "3100", "--token", "abc" }));
}

TEST(ServerArguments, DebugScriptsFlagIsPassedOnlyWhenOn)
{
  EXPECT_EQ(net::splitArguments("--edit" + net::debugScriptsArgument(true) + " --token abc"),
            (Tokens{ "--edit", "--debug-scripts", "--token", "abc" }));
  EXPECT_EQ(net::splitArguments("--edit" + net::debugScriptsArgument(false) + " --token abc"),
            (Tokens{ "--edit", "--token", "abc" }));
}

TEST(ServerArguments, ParsePortArgumentAcceptsWholeDecimalPortsInRange)
{
  EXPECT_EQ(net::parsePortArgument("0"), 0);
  EXPECT_EQ(net::parsePortArgument("3000"), 3000);
  EXPECT_EQ(net::parsePortArgument("65535"), 65535);
}

TEST(ServerArguments, ParsePortArgumentRejectsEverythingElse)
{
  for (const char* text : { "", "65536", "-5", "+5", "41000abc", "abc", " 3000", "3000 ", "99999",
                            "99999999999999999999" })
  {
    EXPECT_FALSE(net::parsePortArgument(text).has_value()) << "'" << text << "'";
  }
}

TEST(ServerArguments, ParseClientTimeoutArgumentAcceptsOffOrTenSecondsToAnHour)
{
  EXPECT_EQ(net::parseClientTimeoutArgument("0"), 0);
  EXPECT_EQ(net::parseClientTimeoutArgument("10"), 10);
  EXPECT_EQ(net::parseClientTimeoutArgument("3600"), 3600);

  for (const char* text : { "", "1", "9", "3601", "-10", "10s", " 10" })
  {
    EXPECT_FALSE(net::parseClientTimeoutArgument(text).has_value()) << "'" << text << "'";
  }
}

TEST(ServerArguments, ParseStatsIntervalArgumentAcceptsWholeSecondsInRange)
{
  EXPECT_EQ(net::parseStatsIntervalArgument("0"), 0);
  EXPECT_EQ(net::parseStatsIntervalArgument("10"), 10);
  EXPECT_EQ(net::parseStatsIntervalArgument("3600"), 3600);
}

TEST(ServerArguments, ParseStatsIntervalArgumentRejectsEverythingElse)
{
  for (const char* text : { "", "3601", "-1", "+10", "10s", " 10", "10 ", "abc", "99999999999999999999" })
  {
    EXPECT_FALSE(net::parseStatsIntervalArgument(text).has_value()) << "'" << text << "'";
  }
}

TEST(ServerArguments, ParseConnectionCountArgumentAcceptsOneToTenThousand)
{
  EXPECT_EQ(net::parseConnectionCountArgument("1"), 1);
  EXPECT_EQ(net::parseConnectionCountArgument("10000"), 10000);

  for (const char* text : { "", "0", "10001", "-1", "+5", "5x", " 5" })
  {
    EXPECT_FALSE(net::parseConnectionCountArgument(text).has_value()) << "'" << text << "'";
  }
}

TEST(ServerArguments, PortZeroIsAccepted)
{
  EXPECT_EQ(net::parsePortArgument("0"), std::optional<int>(0));
  EXPECT_EQ(net::parsePortArgument("65535"), std::optional<int>(65535));
  EXPECT_FALSE(net::parsePortArgument("65536").has_value());
}

TEST(ServerArguments, PortFileArgumentNeedsAValue)
{
  EXPECT_EQ(net::parsePortFileArgument("C:/tmp/port.txt"), std::optional<std::string>("C:/tmp/port.txt"));
  EXPECT_FALSE(net::parsePortFileArgument("").has_value());
}

TEST(ServerArguments, PortFileArgumentsSplitIntoFlagsAndQuotedPath)
{
  const std::filesystem::path file = std::filesystem::path("some dir") / "port.txt";

  const auto arguments = net::splitArguments("--edit" + net::serverPortFileArguments(file));

  EXPECT_EQ(arguments, (Tokens{ "--edit", "--port", "0", "--port-file", file.string() }));
}

TEST(ServerArguments, PortFileArgumentsAreEmptyForAPathWithAQuote)
{
  EXPECT_TRUE(net::serverPortFileArguments(std::filesystem::path("a\"b") / "port.txt").empty());
}

TEST(ServerArguments, PortFileArgumentsAreEmptyForANonAsciiPath)
{
  const std::filesystem::path plain = std::filesystem::path("plain") / "port.txt";
  const std::filesystem::path accented = std::filesystem::path(std::u8string(u8"caf\u00e9")) / "port.txt";

  EXPECT_FALSE(net::serverPortFileArguments(plain).empty());
  EXPECT_TRUE(net::serverPortFileArguments(accented).empty());
}

TEST(ServerArguments, PlayerLimitArgumentsAcceptTheirRangesInKibibytes)
{
  EXPECT_EQ(net::parsePlayerMaxMessageArgument("1"), 1);
  EXPECT_EQ(net::parsePlayerMaxMessageArgument("65536"), 65536);
  EXPECT_EQ(net::parsePlayerRateArgument("0"), 0);
  EXPECT_EQ(net::parsePlayerRateArgument("1048576"), 1048576);
  EXPECT_EQ(net::parsePlayerQueueArgument("1"), 1);
  EXPECT_EQ(net::parsePlayerQueueArgument("524288"), 524288);
}

TEST(ServerArguments, PlayerLimitArgumentsRejectEverythingElse)
{
  for (const char* text : { "", "-1", "+1", "1k", " 1", "99999999999999999999" })
  {
    EXPECT_FALSE(net::parsePlayerMaxMessageArgument(text).has_value()) << "'" << text << "'";
    EXPECT_FALSE(net::parsePlayerRateArgument(text).has_value()) << "'" << text << "'";
    EXPECT_FALSE(net::parsePlayerQueueArgument(text).has_value()) << "'" << text << "'";
  }

  EXPECT_FALSE(net::parsePlayerMaxMessageArgument("0").has_value());
  EXPECT_FALSE(net::parsePlayerMaxMessageArgument("65537").has_value());
  EXPECT_FALSE(net::parsePlayerRateArgument("1048577").has_value());
  EXPECT_FALSE(net::parsePlayerQueueArgument("0").has_value());
  EXPECT_FALSE(net::parsePlayerQueueArgument("524289").has_value());
}

TEST(ServerArguments, ASpawnedServerIsBoundToLoopback)
{
  EXPECT_EQ(net::splitArguments("--edit" + net::spawnedServerBindArgument() + " --token abc"),
            (Tokens{ "--edit", "--bind", "127.0.0.1", "--token", "abc" }));
}

TEST(ServerArguments, BindArgumentNeedsAValue)
{
  EXPECT_EQ(net::parseBindArgument("::1"), std::optional<std::string>("::1"));
  EXPECT_FALSE(net::parseBindArgument("").has_value());
}
