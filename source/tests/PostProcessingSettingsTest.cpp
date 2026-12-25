#include <gtest/gtest.h>

#include "PostProcessingSettings.h"
#include "SettingsStore.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>

namespace {
  namespace post = postProcessingSettings;

  class PostProcessingSettings : public testing::Test {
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

    void seed(const std::string& json) const
    {
      std::ofstream(m_file) << json;
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
  };

  [[nodiscard]] post::PostProcessing everythingChanged()
  {
    return {
      .taa = true,
      .taaCurrentWeight = 0.25f,
      .toneMap = post::ToneMap::acesFitted,
      .autoExposure = true,
      .exposureEv = -1.5f,
      .bloom = true,
      .bloomIntensity = 0.5f,
      .bloomThreshold = 2.0f
    };
  }
}

TEST_F(PostProcessingSettings, DefaultsLeaveTheImageUnchanged)
{
  const SettingsStore settings(m_file);
  const auto values = post::read(settings, post::editorKeys);

  EXPECT_FALSE(values.taa);
  EXPECT_EQ(values.toneMap, post::ToneMap::clamp);
  EXPECT_FALSE(values.autoExposure);
  EXPECT_EQ(values.exposureEv, 0.0f);
  EXPECT_FALSE(values.bloom);
  EXPECT_EQ(values, post::PostProcessing{});
}

TEST_F(PostProcessingSettings, ValuesRoundTripThroughTheFileUnderEachAppsKeys)
{
  {
    SettingsStore settings(m_file);
    post::write(settings, post::editorKeys, everythingChanged());
  }

  const SettingsStore settings(m_file);

  EXPECT_EQ(post::read(settings, post::editorKeys), everythingChanged());
  EXPECT_EQ(post::read(settings, post::clientKeys), post::PostProcessing{});
  EXPECT_TRUE(settings.get<bool>("editor.display.taa", false));
  EXPECT_EQ(settings.get<std::string>("editor.display.toneMap", ""), "acesFitted");
}

TEST_F(PostProcessingSettings, WrongTypesAndUnknownNamesFallBackToDefaults)
{
  seed(R"({
    "client.display.taa": "yes",
    "client.display.taaCurrentWeight": "0.3",
    "client.display.toneMap": "filmic",
    "client.display.autoExposure": 1,
    "client.display.exposureEv": null,
    "client.display.bloom": {},
    "client.display.bloomIntensity": [],
    "client.display.bloomThreshold": "high"
  })");

  const SettingsStore settings(m_file);

  EXPECT_EQ(post::read(settings, post::clientKeys), post::PostProcessing{});
}

TEST_F(PostProcessingSettings, OutOfRangeStoredNumbersAreClamped)
{
  seed(R"({
    "client.display.taaCurrentWeight": 0,
    "client.display.exposureEv": 1e300,
    "client.display.bloomIntensity": -4,
    "client.display.bloomThreshold": 500
  })");

  const SettingsStore settings(m_file);
  const auto values = post::read(settings, post::clientKeys);

  EXPECT_EQ(values.taaCurrentWeight, post::minTaaCurrentWeight);
  EXPECT_EQ(values.exposureEv, post::maxExposureEv);
  EXPECT_EQ(values.bloomIntensity, post::minBloomIntensity);
  EXPECT_EQ(values.bloomThreshold, post::maxBloomThreshold);
}

TEST_F(PostProcessingSettings, ClampReplacesNanAndUnknownOperatorWithDefaults)
{
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();

  const auto values = post::clamp({
    .taaCurrentWeight = nan,
    .toneMap = static_cast<post::ToneMap>(99),
    .exposureEv = -std::numeric_limits<float>::infinity(),
    .bloomIntensity = nan,
    .bloomThreshold = nan
  });

  EXPECT_EQ(values.taaCurrentWeight, post::PostProcessing{}.taaCurrentWeight);
  EXPECT_EQ(values.toneMap, post::ToneMap::clamp);
  EXPECT_EQ(values.exposureEv, post::minExposureEv);
  EXPECT_EQ(values.bloomIntensity, post::PostProcessing{}.bloomIntensity);
  EXPECT_EQ(values.bloomThreshold, post::PostProcessing{}.bloomThreshold);
}

TEST_F(PostProcessingSettings, DescribeNamesWhatIsOn)
{
  const std::string text = post::describe(everythingChanged());

  EXPECT_NE(text.find("TAA on"), std::string::npos);
  EXPECT_NE(text.find("acesFitted"), std::string::npos);
  EXPECT_NE(text.find("automatic exposure"), std::string::npos);
  EXPECT_NE(text.find("bloom on"), std::string::npos);
}
