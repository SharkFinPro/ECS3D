#include "AudioTestHelpers.h"

#include <AudioClip.h>
#include <Log.h>
#include <RingBufferSink.h>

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

TEST_F(AudioClipTest, AFlacFileDecodes)
{
  writeFlac(m_directory / "tone.flac", 8192, -16384, 1000);

  const auto clip = loadAudioClip(m_directory / "tone.flac");

  ASSERT_TRUE(clip);
  EXPECT_EQ(clip->channelCount(), 2u);
  EXPECT_EQ(clip->sampleRate(), sampleRate);
  ASSERT_EQ(clip->frameCount(), 1000u);
  for (std::size_t frame = 0; frame < clip->frameCount(); ++frame)
  {
    ASSERT_NEAR(clip->samples()[frame * 2], 0.25f, 1.0e-4f) << frame;
    ASSERT_NEAR(clip->samples()[frame * 2 + 1], -0.5f, 1.0e-4f) << frame;
  }
}

TEST_F(AudioClipTest, AnMp3FileDecodes)
{
  writeSilentMp3(m_directory / "silence.mp3", 10);

  const auto clip = loadAudioClip(m_directory / "silence.mp3");

  // The exact count: the decoder only trims delay and padding that a LAME tag declares, and there is none.
  ASSERT_TRUE(clip);
  EXPECT_EQ(clip->channelCount(), 2u);
  EXPECT_EQ(clip->sampleRate(), 44100u);
  ASSERT_EQ(clip->frameCount(), 10u * 1152u);
  for (std::size_t i = 0; i < clip->frameCount() * clip->channelCount(); ++i)
  {
    ASSERT_NEAR(clip->samples()[i], 0.0f, 1.0e-6f) << i;
  }
}

TEST_F(AudioClipTest, ASoundOverTheSampleLimitIsRefusedWhole)
{
  // Longer than one decode chunk, so the limit is also crossed after samples have been kept.
  constexpr std::size_t frames = 5000;
  writeWav(m_directory / "long.wav", 1, 2, sampleRate, std::string(frames * 4, '\0'));
  const auto sink = std::make_shared<RingBufferSink>(10);
  Log::addSink(sink);

  const auto atLimit = loadAudioClip(m_directory / "long.wav", frames * 2);
  const auto oneSampleOver = loadAudioClip(m_directory / "long.wav", frames * 2 - 1);
  const auto oneChunkOver = loadAudioClip(m_directory / "long.wav", 4096 * 2);
  Log::removeSink(sink);

  ASSERT_TRUE(atLimit);
  EXPECT_EQ(atLimit->frameCount(), frames);
  EXPECT_FALSE(oneSampleOver);
  EXPECT_FALSE(oneChunkOver);
  const auto entries = sink->snapshot();
  ASSERT_EQ(entries.size(), 2u);
  EXPECT_NE(entries[0].message.find("too long"), std::string::npos) << entries[0].message;
}
