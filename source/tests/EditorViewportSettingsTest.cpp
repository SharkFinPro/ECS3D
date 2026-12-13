#include <gtest/gtest.h>

#include "EditorViewportSettings.h"
#include "SettingsStore.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace {
  class EditorViewportSettings : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();

      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);

      m_file = m_directory / "settings.json";
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
  };
}

TEST_F(EditorViewportSettings, ShowGridDefaultsToTrue)
{
  const SettingsStore settings(m_file);

  EXPECT_TRUE(editorViewportSettings::defaultShowGrid);
  EXPECT_TRUE(editorViewportSettings::readShowGrid(settings));
}

TEST_F(EditorViewportSettings, PreviewEffectsDefaultsToOn)
{
  const SettingsStore settings(m_file);

  EXPECT_TRUE(editorViewportSettings::defaultPreviewEffects);
  EXPECT_TRUE(editorViewportSettings::readPreviewEffects(settings));
}

TEST_F(EditorViewportSettings, PreviewEffectsRoundTripsAndIsIndependentOfTheGrid)
{
  SettingsStore settings(m_file);

  editorViewportSettings::writePreviewEffects(settings, false);
  EXPECT_FALSE(editorViewportSettings::readPreviewEffects(settings));
  EXPECT_TRUE(editorViewportSettings::readShowGrid(settings));

  editorViewportSettings::writePreviewEffects(settings, true);
  EXPECT_TRUE(editorViewportSettings::readPreviewEffects(settings));
}

TEST_F(EditorViewportSettings, StatsReadoutDefaultsToOff)
{
  const SettingsStore settings(m_file);

  EXPECT_FALSE(editorViewportSettings::defaultStatsReadout);
  EXPECT_FALSE(editorViewportSettings::readStatsReadout(settings));
}

TEST_F(EditorViewportSettings, StatsReadoutRoundTripsAndIsIndependentOfTheGrid)
{
  SettingsStore settings(m_file);

  editorViewportSettings::writeStatsReadout(settings, true);
  EXPECT_TRUE(editorViewportSettings::readStatsReadout(settings));
  EXPECT_TRUE(editorViewportSettings::readShowGrid(settings));

  editorViewportSettings::writeStatsReadout(settings, false);
  EXPECT_FALSE(editorViewportSettings::readStatsReadout(settings));
}

TEST_F(EditorViewportSettings, StatsReadoutOfTheWrongTypeFallsBackToTheDefault)
{
  std::filesystem::create_directories(m_directory);
  {
    std::ofstream out(m_file);
    out << R"({"editor.viewport.statsReadout": "yes"})";
  }

  const SettingsStore settings(m_file);

  EXPECT_FALSE(editorViewportSettings::readStatsReadout(settings));
}

TEST_F(EditorViewportSettings, RayTracingDefaultsToOnAndRoundTrips)
{
  SettingsStore settings(m_file);

  EXPECT_TRUE(editorViewportSettings::defaultRayTracing);
  EXPECT_TRUE(editorViewportSettings::readRayTracing(settings));

  editorViewportSettings::writeRayTracing(settings, false);
  EXPECT_FALSE(editorViewportSettings::readRayTracing(settings));

  editorViewportSettings::writeRayTracing(settings, true);
  EXPECT_TRUE(editorViewportSettings::readRayTracing(settings));
}

TEST_F(EditorViewportSettings, RayTracingIsStoredUnderItsPersistedKey)
{
  {
    SettingsStore settings(m_file);
    editorViewportSettings::writeRayTracing(settings, false);
    settings.flush();
  }

  std::ifstream in(m_file);
  const auto contents = std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());

  EXPECT_NE(contents.find("\"editor.display.rayTracing\": false"), std::string::npos) << contents;
}

TEST(RayTracingAtStartup, AppliesOnlyWhenStoredAndSupported)
{
  EXPECT_TRUE(editorViewportSettings::rayTracingAtStartup(true, true));
  EXPECT_FALSE(editorViewportSettings::rayTracingAtStartup(true, false));
  EXPECT_FALSE(editorViewportSettings::rayTracingAtStartup(false, true));
  EXPECT_FALSE(editorViewportSettings::rayTracingAtStartup(false, false));
}

TEST_F(EditorViewportSettings, ShowGridRoundTripsBothValues)
{
  SettingsStore settings(m_file);

  editorViewportSettings::writeShowGrid(settings, false);
  EXPECT_FALSE(editorViewportSettings::readShowGrid(settings));

  editorViewportSettings::writeShowGrid(settings, true);
  EXPECT_TRUE(editorViewportSettings::readShowGrid(settings));
}

TEST_F(EditorViewportSettings, ShowGridIsStoredUnderItsPersistedKey)
{
  // The literal key a user's existing settings file holds; renaming the constant would reset it.
  std::filesystem::create_directories(m_directory);
  {
    std::ofstream out(m_file);
    out << R"({"editor.viewport.showGrid": false})";
  }

  const SettingsStore settings(m_file);

  EXPECT_FALSE(editorViewportSettings::readShowGrid(settings));
}

TEST_F(EditorViewportSettings, WritingShowGridUsesTheSamePersistedKey)
{
  {
    SettingsStore settings(m_file);
    editorViewportSettings::writeShowGrid(settings, false);
    settings.flush();
  }

  std::ifstream in(m_file);
  const auto contents = std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());

  EXPECT_NE(contents.find("\"editor.viewport.showGrid\": false"), std::string::npos) << contents;
}
