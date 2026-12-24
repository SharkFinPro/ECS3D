#include <DotnetRuntimeHelp.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

TEST(DotnetRuntimeHelpTest, NamesTheRuntimeEveryShippedAssemblyTargets)
{
  const auto help = dotnetRuntimeHelp();
  const std::regex target(R"(<TargetFramework>net(\d+)\.\d+</TargetFramework>)");
  const auto source = std::filesystem::path(ECS3D_SOURCE_DIR) / "source";

  std::vector<std::filesystem::path> projects{ source / "apps" / "launcher" / "ECS3DLauncher.csproj" };
  for (const auto& entry : std::filesystem::recursive_directory_iterator(source / "libs"))
  {
    if (entry.path().extension() == ".csproj")
    {
      projects.push_back(entry.path());
    }
  }

  // The launcher, the transport and the script bridge.
  EXPECT_GE(projects.size(), 3u);

  for (const auto& path : projects)
  {
    std::ifstream file(path);
    ASSERT_TRUE(file.is_open()) << "cannot open " << path.string();
    std::ostringstream text;
    text << file.rdbuf();

    const auto project = text.str();
    std::smatch match;
    ASSERT_TRUE(std::regex_search(project, match, target)) << path.string();
    EXPECT_NE(help.find(".NET " + match[1].str() + " Runtime"), std::string::npos)
      << path.string() << " disagrees with: " << help;
  }
}

TEST(DotnetRuntimeHelpTest, SaysWhereToDownloadTheRuntime)
{
  EXPECT_NE(dotnetRuntimeHelp().find("https://dotnet.microsoft.com/download"), std::string::npos);
}

TEST(DotnetRuntimeHelpTest, AMissingFrameworkGetsTheSameHelp)
{
  const auto message = runtimeInitFailureMessage(static_cast<int>(0x80008096u));

  EXPECT_NE(message.find(dotnetRuntimeHelp()), std::string::npos) << message;
}

TEST(DotnetRuntimeHelpTest, OtherInitFailuresKeepOnlyTheirCode)
{
  const int invalidConfigFile = static_cast<int>(0x80008093u);
  const auto message = runtimeInitFailureMessage(invalidConfigFile);

  EXPECT_NE(message.find(std::to_string(invalidConfigFile)), std::string::npos) << message;
  EXPECT_EQ(message.find(dotnetRuntimeHelp()), std::string::npos) << message;
}
