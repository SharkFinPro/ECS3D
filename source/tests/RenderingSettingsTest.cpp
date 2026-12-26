#include <gtest/gtest.h>

#include "RenderingSettings.h"
#include "RenderingTypeConversion.h"
#include "SettingsStore.h"

#include <filesystem>
#include <string>
#include <system_error>

namespace {
  namespace rendering = renderingSettings;
  using rendering::RenderingType;

  class RenderingSettings : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();

      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
      std::filesystem::create_directories(m_directory, error);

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

TEST_F(RenderingSettings, DefaultsToDeferred)
{
  const SettingsStore settings(m_file);

  EXPECT_EQ(rendering::load(settings, rendering::editorKey), RenderingType::deferred);
  EXPECT_EQ(rendering::load(settings, rendering::clientKey), RenderingType::deferred);
}

TEST_F(RenderingSettings, RoundTripsEveryTypeUnderEachAppsKey)
{
  for (const auto type : { RenderingType::forward, RenderingType::rayTraced, RenderingType::deferred })
  {
    {
      SettingsStore settings(m_file);
      rendering::save(settings, rendering::editorKey, type);
    }

    const SettingsStore settings(m_file);

    EXPECT_EQ(rendering::load(settings, rendering::editorKey), type);
    EXPECT_EQ(rendering::load(settings, rendering::clientKey), RenderingType::deferred);
    EXPECT_EQ(settings.get<std::string>("editor.display.renderingType", ""), rendering::name(type));
  }
}

TEST_F(RenderingSettings, AnUnknownOrMistypedValueReadsAsDeferred)
{
  SettingsStore settings(m_file);

  settings.set(rendering::editorKey, std::string("raster"));
  EXPECT_EQ(rendering::load(settings, rendering::editorKey), RenderingType::deferred);

  settings.set(rendering::editorKey, 1);
  EXPECT_EQ(rendering::load(settings, rendering::editorKey), RenderingType::deferred);
}

TEST(RenderingSupport, RayTracingFallsBackToDeferredWhereUnsupported)
{
  EXPECT_EQ(rendering::supportedType(RenderingType::rayTraced, false), RenderingType::deferred);
  EXPECT_EQ(rendering::supportedType(RenderingType::rayTraced, true), RenderingType::rayTraced);
  EXPECT_EQ(rendering::supportedType(RenderingType::forward, false), RenderingType::forward);
}

TEST(RenderingTypeConversion, OnlyRayTracedTurnsRayTracingOn)
{
  EXPECT_EQ(toViewShading(RenderingType::deferred), vke::ViewShading::deferred);
  EXPECT_EQ(toViewShading(RenderingType::forward), vke::ViewShading::forward);
  EXPECT_FALSE(usesRayTracing(RenderingType::deferred));
  EXPECT_FALSE(usesRayTracing(RenderingType::forward));
  EXPECT_TRUE(usesRayTracing(RenderingType::rayTraced));
}
