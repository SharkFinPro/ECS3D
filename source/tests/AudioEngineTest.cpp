#include "AudioTestHelpers.h"

#include <algorithm>
#include <limits>
#include <memory>

using namespace audioFixtures;

namespace {
  constexpr float silence = 1.0e-5f;
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  class AudioEngineTest : public AudioTest {
  protected:
    AudioClipHandle tone(const std::string& name, const float seconds, const std::uint32_t rate = sampleRate) const
    {
      writeTone(m_directory / name, seconds, 1, rate);
      return m_engine.loadClip(m_directory / name);
    }
  };
}

TEST_F(AudioEngineTest, AnEngineWithoutADeviceTakesItsFormatFromTheConfig)
{
  const AudioEngine engine{ AudioEngineConfig{ AudioOutput::none, 22050, 1 } };

  EXPECT_FALSE(engine.hasDevice());
  EXPECT_EQ(engine.sampleRate(), 22050u);
  EXPECT_EQ(engine.channelCount(), 1u);
}

TEST_F(AudioEngineTest, PlayingRendersSoundAndStoppingSilencesIt)
{
  EXPECT_LT(measure(m_engine).left, silence);

  const VoiceId voice = m_engine.play(m_tone);
  ASSERT_TRUE(voice);
  EXPECT_TRUE(m_engine.isPlaying(voice));
  EXPECT_GT(measure(m_engine).left, 0.1f);

  m_engine.stop(voice);
  EXPECT_FALSE(m_engine.isPlaying(voice));
  EXPECT_EQ(m_engine.voiceCount(), 0u);
  EXPECT_LT(measure(m_engine).left, silence);
}

TEST_F(AudioEngineTest, APausedVoiceIsSilentUntilResumed)
{
  const VoiceId voice = m_engine.play(m_tone);

  m_engine.setPaused(voice, true);
  EXPECT_FALSE(m_engine.isPlaying(voice));
  EXPECT_LT(measure(m_engine).left, silence);

  m_engine.setPaused(voice, false);
  EXPECT_TRUE(m_engine.isPlaying(voice));
  EXPECT_GT(measure(m_engine).left, 0.1f);
}

TEST_F(AudioEngineTest, ANonLoopingVoiceEndsAndIsFreed)
{
  const VoiceId voice = m_engine.play(tone("short.wav", 0.05f));
  render(m_engine, sampleRate / 10);

  EXPECT_FALSE(m_engine.isPlaying(voice));
  EXPECT_EQ(m_engine.voiceCount(), 1u);
  m_engine.collectFinished();
  EXPECT_EQ(m_engine.voiceCount(), 0u);
}

TEST_F(AudioEngineTest, AFinishedVoiceCannotBeRevived)
{
  const auto clip = tone("short.wav", 0.05f);
  const VoiceId resumed = m_engine.play(clip);
  const VoiceId updated = m_engine.play(clip);
  render(m_engine, sampleRate / 10);

  m_engine.setPaused(resumed, false);
  m_engine.update(updated, VoiceParams{ .looping = true });

  EXPECT_EQ(m_engine.voiceCount(), 0u);
  EXPECT_LT(measure(m_engine).left, silence);
}

TEST_F(AudioEngineTest, ALoopingVoiceOutlivesItsClip)
{
  const VoiceId voice = m_engine.play(tone("short.wav", 0.05f), VoiceParams{ .looping = true });
  render(m_engine, sampleRate / 2);
  m_engine.collectFinished();

  EXPECT_TRUE(m_engine.isPlaying(voice));
  EXPECT_GT(measure(m_engine).left, 0.1f);
}

TEST_F(AudioEngineTest, AStaleIdNeverTouchesANewerVoice)
{
  const VoiceId old = m_engine.play(m_tone);
  m_engine.stop(old);
  const VoiceId current = m_engine.play(m_tone);
  ASSERT_EQ(current.index, old.index);
  EXPECT_NE(current, old);

  m_engine.update(old, VoiceParams{ .gain = 0.0f });
  m_engine.setPaused(old, true);
  m_engine.stop(old);
  m_engine.stop(VoiceId{});

  EXPECT_FALSE(m_engine.isPlaying(old));
  EXPECT_TRUE(m_engine.isPlaying(current));
  EXPECT_GT(measure(m_engine).left, 0.1f);
}

TEST_F(AudioEngineTest, AVoiceHoldsItsClipUntilItEnds)
{
  auto clip = tone("short.wav", 0.2f);
  const std::weak_ptr<const AudioClip> watch = clip;
  ASSERT_TRUE(m_engine.play(clip));
  clip.reset();

  EXPECT_GT(measure(m_engine).left, 0.1f);
  EXPECT_FALSE(watch.expired());

  render(m_engine, sampleRate / 4);
  m_engine.collectFinished();
  EXPECT_TRUE(watch.expired());
}

TEST_F(AudioEngineTest, PlayingNoClipGivesADeadId)
{
  EXPECT_FALSE(m_engine.play(nullptr));
  EXPECT_EQ(m_engine.voiceCount(), 0u);
}

TEST_F(AudioEngineTest, AClipPlaysAtItsOwnSampleRate)
{
  const VoiceId voice = m_engine.play(tone("slow.wav", 0.2f, 24000));

  render(m_engine, sampleRate * 15 / 100);
  EXPECT_TRUE(m_engine.isPlaying(voice));
  render(m_engine, sampleRate / 10);
  EXPECT_FALSE(m_engine.isPlaying(voice));
}

TEST_F(AudioEngineTest, PitchChangesHowFastAVoiceEnds)
{
  const auto clip = tone("short.wav", 0.2f);
  const VoiceId normal = m_engine.play(clip);
  const VoiceId fast = m_engine.play(clip, VoiceParams{ .pitch = 2.0f });
  render(m_engine, sampleRate * 15 / 100);

  EXPECT_TRUE(m_engine.isPlaying(normal));
  EXPECT_FALSE(m_engine.isPlaying(fast));
}

TEST_F(AudioEngineTest, GainScalesTheOutputAndUpdateChangesIt)
{
  const VoiceId voice = m_engine.play(m_tone);
  const float full = measure(m_engine).left;

  m_engine.update(voice, VoiceParams{ .gain = 0.25f });

  EXPECT_NEAR(measure(m_engine).left, full * 0.25f, full * 0.01f);
}

TEST_F(AudioEngineTest, TwoVoicesSum)
{
  ASSERT_TRUE(m_engine.play(m_tone));
  ASSERT_TRUE(m_engine.play(m_tone));
  const float both = measure(m_engine).left;

  AudioEngine single{ AudioEngineConfig{ AudioOutput::none, sampleRate, 2 } };
  ASSERT_TRUE(single.play(m_tone));
  const float one = measure(single).left;

  EXPECT_NEAR(both, 2.0f * one, one * 0.02f);
}

TEST_F(AudioEngineTest, TheMasterVolumeIsClampedAndCanSilence)
{
  ASSERT_TRUE(m_engine.play(m_tone, VoiceParams{ .looping = true }));
  const float full = measure(m_engine).left;

  m_engine.setMasterVolume(0.0f);
  EXPECT_LT(measure(m_engine).left, silence);

  m_engine.setMasterVolume(notANumber);
  EXPECT_LT(measure(m_engine).left, silence);

  m_engine.setMasterVolume(5.0f);
  EXPECT_NEAR(measure(m_engine).left, full, full * 0.01f);

  m_engine.setMasterVolume(-1.0f);
  EXPECT_LT(measure(m_engine).left, silence);
}

TEST_F(AudioEngineTest, NonFiniteParametersStillGiveFiniteSamples)
{
  VoiceParams params;
  params.gain = notANumber;
  params.pitch = infinity;
  params.spatial = true;
  params.position = { notANumber, infinity, -infinity };
  params.minDistance = notANumber;
  params.maxDistance = infinity;

  const VoiceId voice = m_engine.play(m_tone, params);
  ASSERT_TRUE(voice);
  const auto first = render(m_engine, 4800);
  params.pitch = notANumber;
  params.position = glm::vec3(std::numeric_limits<float>::max());
  m_engine.update(voice, params);
  m_engine.setListener(glm::vec3(-std::numeric_limits<float>::max()), { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f });
  const auto second = render(m_engine, 4800);

  EXPECT_TRUE(std::ranges::all_of(first, [](const float s) { return std::isfinite(s); }));
  EXPECT_TRUE(std::ranges::all_of(second, [](const float s) { return std::isfinite(s); }));
  EXPECT_TRUE(std::ranges::any_of(first, [](const float s) { return std::abs(s) > 0.1f; }));
}
