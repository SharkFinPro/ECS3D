#include <gtest/gtest.h>

#include "AudioSettings.h"
#include "SettingsStore.h"

#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>

namespace {
  namespace audio = audioSettings;

  class AudioSettings : public testing::Test {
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

  constexpr audio::Volumes changed{ .master = 0.75f, .music = 0.5f, .effects = 0.25f, .voice = 0.0f,
                                   .ambience = 0.125f };
}

TEST_F(AudioSettings, EveryVolumeStartsFull)
{
  const SettingsStore settings(m_file);

  EXPECT_EQ(audio::load(settings, audio::clientKeys), (audio::Volumes{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }));
}

TEST_F(AudioSettings, VolumesRoundTripThroughTheFileUnderEachAppsKeys)
{
  {
    SettingsStore settings(m_file);
    audio::save(settings, audio::editorKeys, changed);
  }

  const SettingsStore settings(m_file);
  EXPECT_EQ(audio::load(settings, audio::editorKeys), changed);
  EXPECT_EQ(audio::load(settings, audio::clientKeys), audio::Volumes{});
}

TEST_F(AudioSettings, TheKeysAreTheDocumentedNames)
{
  seed(R"({"client.audio.master":0.1,"client.audio.music":0.2,"client.audio.effects":0.3,"client.audio.voice":0.4,)"
       R"("client.audio.ambience":0.9,"editor.audio.ambience":0.95,)"
       R"("editor.audio.master":0.5,"editor.audio.music":0.6,"editor.audio.effects":0.7,"editor.audio.voice":0.8})");
  const SettingsStore settings(m_file);

  EXPECT_EQ(audio::load(settings, audio::clientKeys), (audio::Volumes{ 0.1f, 0.2f, 0.3f, 0.4f, 0.9f }));
  EXPECT_EQ(audio::load(settings, audio::editorKeys), (audio::Volumes{ 0.5f, 0.6f, 0.7f, 0.8f, 0.95f }));
}

TEST_F(AudioSettings, ABadStoredValueIsClampedOrReadsTheDefault)
{
  seed(R"({"client.audio.master":-3,"client.audio.music":1e300,"client.audio.effects":"loud",)"
       R"("client.audio.voice":null,"client.audio.ambience":2})");
  const SettingsStore settings(m_file);

  EXPECT_EQ(audio::load(settings, audio::clientKeys), (audio::Volumes{ 0.0f, 1.0f, 1.0f, 1.0f, 1.0f }));
}

TEST_F(AudioSettings, SavingClampsAndReplacesNonFiniteVolumes)
{
  SettingsStore settings(m_file);
  audio::save(settings, audio::clientKeys, changed);
  audio::save(settings, audio::clientKeys,
              { .master = std::numeric_limits<float>::quiet_NaN(), .music = 4.0f, .effects = -1.0f,
                .voice = -std::numeric_limits<float>::infinity(), .ambience = -2.0f });

  EXPECT_EQ(settings.get<float>(audio::clientKeys.master, -1.0f), 1.0f);
  EXPECT_EQ(settings.get<float>(audio::clientKeys.music, -1.0f), 1.0f);
  EXPECT_EQ(settings.get<float>(audio::clientKeys.effects, -1.0f), 0.0f);
  EXPECT_EQ(settings.get<float>(audio::clientKeys.voice, -1.0f), 1.0f);
  EXPECT_EQ(settings.get<float>(audio::clientKeys.ambience, -1.0f), 0.0f);
}

TEST_F(AudioSettings, AFileWithoutTheAmbienceKeyLoadsItFull)
{
  seed(R"({"client.audio.effects":0.25})");
  const SettingsStore settings(m_file);

  EXPECT_EQ(audio::load(settings, audio::clientKeys), (audio::Volumes{ .effects = 0.25f, .ambience = 1.0f }));
}
