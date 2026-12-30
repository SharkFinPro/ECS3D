#include <gtest/gtest.h>

#include "RenderQualitySettings.h"
#include "SettingsStore.h"

#include <filesystem>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace {
  namespace quality = renderQualitySettings;
  using quality::RenderQuality;

  class RenderQualitySettings : public testing::Test {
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

  const RenderQuality changedQuality {
    .levelOfDetail = false,
    .pixelError = 2.5f,
    .finestModelLevel = 2,
    .maxTextureSize = 2048,
    .compressTextures = false
  };
}

TEST_F(RenderQualitySettings, AnEmptyStoreReadsAsTheDefaults)
{
  const SettingsStore settings(m_file);

  EXPECT_EQ(quality::load(settings), RenderQuality {});
  EXPECT_TRUE(quality::load(settings).levelOfDetail);
  EXPECT_TRUE(quality::load(settings).compressTextures);
}

TEST_F(RenderQualitySettings, RoundTripsThroughTheFileUnderItsKeys)
{
  {
    SettingsStore settings(m_file);
    quality::save(settings, changedQuality);
  }

  const SettingsStore settings(m_file);

  EXPECT_EQ(quality::load(settings), changedQuality);
  EXPECT_FALSE(settings.get<bool>("display.levelOfDetail", true));
  EXPECT_FLOAT_EQ(settings.get<float>("display.levelOfDetailPixelError", 0.0f), 2.5f);
  EXPECT_EQ(settings.get<int>("display.finestModelLevel", 0), 2);
  EXPECT_EQ(settings.get<int>("display.maxTextureSize", 0), 2048);
  EXPECT_FALSE(settings.get<bool>("display.compressTextures", true));
}

TEST_F(RenderQualitySettings, ASecondStoreOnTheSameFileSeesTheSavedValues)
{
  SettingsStore editor(m_file);
  quality::save(editor, changedQuality);
  editor.flush();

  const SettingsStore client(m_file);

  EXPECT_EQ(quality::load(client), changedQuality);
}

TEST_F(RenderQualitySettings, ClampsNumbersIntoTheirRanges)
{
  SettingsStore settings(m_file);

  settings.set(quality::pixelErrorKey, 1e300);
  settings.set(quality::finestModelLevelKey, 1e300);
  EXPECT_FLOAT_EQ(quality::load(settings).pixelError, quality::maxPixelError);
  EXPECT_EQ(quality::load(settings).finestModelLevel, quality::maxModelLevel);

  settings.set(quality::pixelErrorKey, -1e300);
  settings.set(quality::finestModelLevelKey, -5);
  EXPECT_FLOAT_EQ(quality::load(settings).pixelError, quality::minPixelError);
  EXPECT_EQ(quality::load(settings).finestModelLevel, 0);

  settings.set(quality::pixelErrorKey, std::numeric_limits<double>::quiet_NaN());
  EXPECT_FLOAT_EQ(quality::load(settings).pixelError, 1.0f);
}

TEST_F(RenderQualitySettings, APixelErrorIsSnappedToTenthsWhenLoaded)
{
  SettingsStore settings(m_file);

  // What the slider saved before it snapped, the ends of the range and a value just past each.
  for (const auto& [stored, loaded] : { std::pair { 1.0043, 1.0f }, std::pair { 0.5, 0.5f },
                                        std::pair { 8.0, 8.0f }, std::pair { 0.4999, 0.5f },
                                        std::pair { 8.0001, 8.0f }, std::pair { 7.96, 8.0f } })
  {
    settings.set(quality::pixelErrorKey, stored);
    EXPECT_EQ(quality::load(settings).pixelError, loaded) << stored;
    EXPECT_EQ(quality::clamp({ .pixelError = static_cast<float>(stored) }).pixelError, loaded) << stored;
  }
}

TEST_F(RenderQualitySettings, AnUnsupportedTextureSizeReadsAsNoLimit)
{
  SettingsStore settings(m_file);

  for (const int size : { 4096, 2048, 1024 })
  {
    settings.set(quality::maxTextureSizeKey, size);
    EXPECT_EQ(quality::load(settings).maxTextureSize, size);
  }

  for (const double size : { 512.0, 1500.0, 2048.5, -1.0, 8192.0, 1e300 })
  {
    settings.set(quality::maxTextureSizeKey, size);
    EXPECT_EQ(quality::load(settings).maxTextureSize, 0) << size;
  }
}

TEST_F(RenderQualitySettings, MistypedValuesReadAsTheDefaults)
{
  SettingsStore settings(m_file);

  for (const auto* key : { quality::levelOfDetailKey, quality::pixelErrorKey, quality::finestModelLevelKey,
                           quality::maxTextureSizeKey, quality::compressTexturesKey })
  {
    settings.set(key, std::string("2048"));
  }

  EXPECT_EQ(quality::load(settings), RenderQuality {});
}

TEST(RenderQualityDescription, NamesEverySetting)
{
  EXPECT_EQ(quality::describe({}),
            "level of detail on (1 px error, model level 0), largest texture no limit, texture compression on");
  EXPECT_EQ(quality::describe(changedQuality),
            "level of detail off, largest texture 2048, texture compression off");
}

TEST(RenderQualityClamp, SnapsADraggedPixelErrorToTenths)
{
  EXPECT_FLOAT_EQ(quality::snapPixelError(1.9731f), 2.0f);
  EXPECT_FLOAT_EQ(quality::snapPixelError(1.0199f), 1.0f);
  EXPECT_FLOAT_EQ(quality::snapPixelError(0.5f), 0.5f);
  EXPECT_FLOAT_EQ(quality::snapPixelError(2.3401f), 2.3f);
}
