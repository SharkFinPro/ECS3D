#include <gtest/gtest.h>

#include "KeyEventLog.h"

#include <cstddef>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>

namespace {
  // The body of ScriptBridge's Key enum, comments removed.
  std::string keyEnumBody()
  {
    std::ifstream file(std::string(ECS3D_SOURCE_DIR)
                       + "/source/libs/scripting/ScriptBridge/components/InputUtils.cs");
    const std::string source{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };

    const std::size_t declaration = source.find("public enum Key");
    if (declaration == std::string::npos)
    {
      return {};
    }

    const std::size_t open = source.find('{', declaration);
    const std::string body = source.substr(open + 1, source.find('}', open) - open - 1);
    return std::regex_replace(body, std::regex("//[^\n]*"), "");
  }
}

TEST(ScriptKeyEnum, NamesExactlyTheExposedKeys)
{
  const std::string body = keyEnumBody();
  const std::regex member("\\w+\\s*=\\s*(\\d+)");

  std::set<int> named;
  for (std::sregex_iterator it(body.begin(), body.end(), member), end; it != end; ++it)
  {
    EXPECT_TRUE(named.insert(std::stoi((*it)[1].str())).second) << it->str();
  }

  std::set<int> exposed;
  for (const auto& [first, last] : input::exposedKeys)
  {
    for (int key = first; key <= last; ++key)
    {
      exposed.insert(key);
    }
  }

  EXPECT_EQ(named, exposed);
}
