#include "AudioTestHelpers.h"

#include <AudioClip.h>

#include <algorithm>
#include <cstring>
#include <limits>

using namespace audioFixtures;

namespace {
  class AudioClipTest : public AudioFileTest {};
}

TEST_F(AudioClipTest, AClipReportsItsDurationAndChannelCount)
{
  writeTone(m_directory / "stereo.wav", 0.5f, 2, 22050);
  writeTone(m_directory / "mono.wav", 1.0f);
  const auto stereo = loadAudioClip(m_directory / "stereo.wav");
  const auto mono = loadAudioClip(m_directory / "mono.wav");

  ASSERT_TRUE(stereo);
  ASSERT_TRUE(mono);
  EXPECT_EQ(stereo->channelCount(), 2u);
  EXPECT_EQ(stereo->sampleRate(), 22050u);
  EXPECT_NEAR(stereo->durationSeconds(), 0.5f, 1.0e-3f);
  EXPECT_EQ(mono->channelCount(), 1u);
  EXPECT_NEAR(mono->durationSeconds(), 1.0f, 1.0e-3f);
}

TEST_F(AudioClipTest, AFileWithNothingToPlayLoadsAsNull)
{
  std::ofstream(m_directory / "empty.wav", std::ios::binary).flush();
  std::ofstream(m_directory / "garbage.wav", std::ios::binary) << "this is not a sound file at all";
  writeWav(m_directory / "headerOnly.wav", 1, 1, sampleRate, "");
  std::filesystem::create_directories(m_directory / "folder.wav");
  writeTone(m_directory / "tone.wav", 0.1f);

  for (const char* name : { "missing.wav", "empty.wav", "garbage.wav", "headerOnly.wav", "folder.wav" })
  {
    EXPECT_FALSE(loadAudioClip(m_directory / name)) << name;
  }

  EXPECT_TRUE(loadAudioClip(m_directory / "tone.wav"));
}

TEST_F(AudioClipTest, AFileWithANonAsciiNameLoads)
{
  const auto path = m_directory / std::filesystem::path(u8"s\u00f6und_\u97f3.wav");
  writeTone(path, 0.1f);

  EXPECT_TRUE(loadAudioClip(path));
}

TEST_F(AudioClipTest, NonFiniteSamplesInAFileAreZeroed)
{
  std::string data;
  for (const float sample : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 0.25f })
  {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &sample, sizeof(bits));
    append(data, bits, 4);
  }
  writeWav(m_directory / "float.wav", 3, 1, sampleRate, data);

  const auto clip = loadAudioClip(m_directory / "float.wav");

  ASSERT_TRUE(clip);
  ASSERT_EQ(clip->frameCount(), 3u);
  EXPECT_FLOAT_EQ(clip->samples()[0], 0.0f);
  EXPECT_FLOAT_EQ(clip->samples()[1], 0.0f);
  EXPECT_FLOAT_EQ(clip->samples()[2], 0.25f);
}
