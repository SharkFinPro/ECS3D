#include <gtest/gtest.h>

#include "ServerUsage.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>

TEST(ServerUsage, NamesEveryFlagTheServerAccepts)
{
  std::ifstream file(std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "apps" / "server" / "main.cpp");
  ASSERT_TRUE(file.is_open());
  const std::string source{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};

  // The log file flags are parsed by addFileSinkFromArguments rather than main.cpp.
  std::set<std::string> flags{"--log-file", "--no-log-file"};
  const std::regex accepted(R"re((?:arg == |isValueFlag\(arg, )"(--[a-z-]+)")re");
  for (std::sregex_iterator match(source.begin(), source.end(), accepted), end; match != end; ++match)
  {
    flags.insert((*match)[1].str());
  }

  ASSERT_TRUE(flags.contains("--port"));
  ASSERT_TRUE(flags.contains("--token"));
  for (const auto& flag : flags)
  {
    EXPECT_NE(serverUsage.find("\n  " + flag + " "), std::string_view::npos) << flag;
  }
}
