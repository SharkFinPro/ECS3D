#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {
  nlohmann::json configurePresets()
  {
    const auto path = std::filesystem::path(ECS3D_SOURCE_DIR) / "CMakePresets.json";
    std::ifstream file(path);
    EXPECT_TRUE(file.is_open()) << "cannot open " << path.string();
    if (!file.is_open())
    {
      return nlohmann::json::array();
    }

    const auto presets = nlohmann::json::parse(file, nullptr, false);
    EXPECT_FALSE(presets.is_discarded()) << path.string() << " is not valid JSON";
    if (presets.is_discarded())
    {
      return nlohmann::json::array();
    }

    return presets.value("configurePresets", nlohmann::json::array());
  }

  nlohmann::json findPreset(const std::string& name)
  {
    for (const auto& preset : configurePresets())
    {
      if (preset.value("name", "") == name)
      {
        return preset;
      }
    }

    ADD_FAILURE() << "no configure preset named " << name;
    return nullptr;
  }

  std::string cacheVariable(const nlohmann::json& preset, const std::string& key)
  {
    return preset.value("cacheVariables", nlohmann::json::object()).value(key, "");
  }

  // The build folder a preset writes, relative to the source directory.
  std::string buildFolder(const nlohmann::json& preset)
  {
    auto source = preset;
    while (!source.is_null() && !source.contains("binaryDir") && source.contains("inherits"))
    {
      source = findPreset(source.value("inherits", ""));
    }

    std::string folder = source.is_null() ? "" : source.value("binaryDir", "");
    constexpr std::string_view sourcePrefix = "${sourceDir}/";
    constexpr std::string_view presetName = "${presetName}";

    if (folder.starts_with(sourcePrefix))
    {
      folder.erase(0, sourcePrefix.size());
    }

    if (const auto at = folder.find(presetName); at != std::string::npos)
    {
      folder.replace(at, presetName.size(), preset.value("name", ""));
    }

    return folder;
  }

  // The root .gitignore's patterns that name a top-level entry.
  std::vector<std::string> rootIgnorePatterns()
  {
    const auto path = std::filesystem::path(ECS3D_SOURCE_DIR) / ".gitignore";
    std::ifstream file(path);
    EXPECT_TRUE(file.is_open()) << "cannot open " << path.string();

    std::vector<std::string> patterns;
    for (std::string line; std::getline(file, line);)
    {
      while (!line.empty() && (line.back() == '\r' || line.back() == '/'))
      {
        line.pop_back();
      }

      if (!line.empty() && line.front() != '#' && line.find('/') == std::string::npos)
      {
        patterns.push_back(line);
      }
    }

    return patterns;
  }

  // Exact names and single-wildcard patterns only.
  bool matches(const std::string& pattern, const std::string& name)
  {
    const auto star = pattern.find('*');
    if (star == std::string::npos)
    {
      return pattern == name;
    }

    const auto suffix = pattern.substr(star + 1);
    return name.size() >= star + suffix.size() && name.starts_with(pattern.substr(0, star)) && name.ends_with(suffix);
  }

  bool isIgnored(const std::vector<std::string>& patterns, const std::string& name)
  {
    return std::ranges::any_of(patterns, [&name](const std::string& pattern) { return matches(pattern, name); });
  }
}

TEST(PresetsTest, ProfilePresetIsAnOptimizedBuildWithDebugInfoAndTheProfileOption)
{
  const auto preset = findPreset("ecs3d-profile");
  ASSERT_FALSE(preset.is_null());

  EXPECT_EQ(preset.value("inherits", ""), "ecs3d-base");
  EXPECT_EQ(cacheVariable(preset, "CMAKE_BUILD_TYPE"), "RelWithDebInfo");
  EXPECT_EQ(cacheVariable(preset, "ECS3D_PROFILE"), "ON");
}

TEST(PresetsTest, ReleasePresetStaysApartFromTheProfilePreset)
{
  const auto preset = findPreset("ecs3d-release");
  ASSERT_FALSE(preset.is_null());

  EXPECT_EQ(cacheVariable(preset, "CMAKE_BUILD_TYPE"), "Release");
  EXPECT_EQ(cacheVariable(preset, "ECS3D_PROFILE"), "");
}

TEST(PresetsTest, EveryBuildFolderAPresetWritesIsIgnored)
{
  const auto patterns = rootIgnorePatterns();
  int checked = 0;

  for (const auto& preset : configurePresets())
  {
    if (preset.value("hidden", false))
    {
      continue;
    }

    const auto folder = buildFolder(preset);
    ASSERT_FALSE(folder.empty()) << preset.value("name", "");
    EXPECT_TRUE(isIgnored(patterns, folder)) << folder << " is not in .gitignore";
    ++checked;
  }

  EXPECT_GT(checked, 0);
  EXPECT_FALSE(isIgnored(patterns, "source"));
}
