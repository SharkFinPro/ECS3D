#include <gtest/gtest.h>

#include "InterpolationSettings.h"
#include "SettingsStore.h"
#include "TransformInterpolator.h"

#include <filesystem>
#include <system_error>
#include <utility>

namespace {
  class InterpolationSettings : public testing::Test {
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

TEST_F(InterpolationSettings, DefaultsToTheInterpolatorsDelayUnderPersistedNames)
{
  const SettingsStore settings(m_file);

  EXPECT_STREQ(interpolationSettings::clientDelayKey, "client.network.interpolationDelayMs");
  EXPECT_STREQ(interpolationSettings::editorDelayKey, "editor.network.interpolationDelayMs");
  EXPECT_EQ(interpolationSettings::readDelayMs(settings, interpolationSettings::clientDelayKey), 60);
  EXPECT_DOUBLE_EQ(interpolationSettings::defaultDelayMs / 1000.0, TransformInterpolator::defaultDelay);
}

TEST_F(InterpolationSettings, IsClampedOnWriteAndOnRead)
{
  SettingsStore settings(m_file);
  const char* key = interpolationSettings::editorDelayKey;

  for (const auto& [written, read] : { std::pair{ -5, 0 }, std::pair{ 0, 0 }, std::pair{ 120, 120 },
                                       std::pair{ 9000, 250 } })
  {
    interpolationSettings::writeDelayMs(settings, key, written);
    EXPECT_EQ(settings.get<int>(key, -1), read);
  }

  settings.set(key, 1.0e300);
  EXPECT_EQ(interpolationSettings::readDelayMs(settings, key), 250);
  settings.set(key, -1.0e300);
  EXPECT_EQ(interpolationSettings::readDelayMs(settings, key), 0);
}
