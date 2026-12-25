#include "AudioTestHelpers.h"

#include <AudioAttenuation.h>

#include <limits>

#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

using namespace audioFixtures;

namespace {
  constexpr float silence = 1.0e-5f;
  constexpr glm::vec3 up{ 0.0f, 1.0f, 0.0f };
  constexpr glm::vec3 ahead{ 0.0f, 0.0f, 1.0f };
  // Looking along +z the screen's right is -x: glm::lookAt takes cross(forward, up) as right, and the free camera's
  // strafe-right in vke::Camera points the same way.
  constexpr glm::vec3 screenRight{ -1.0f, 0.0f, 0.0f };

  VoiceParams spatialAt(const glm::vec3& position, const float minDistance = 1.0f, const float maxDistance = 21.0f)
  {
    return VoiceParams{ .looping = true, .spatial = true, .position = position, .minDistance = minDistance,
                        .maxDistance = maxDistance };
  }

  // miniaudio's device thread flushes denormals to zero; renderFrames on a test thread does not by itself.
  class FlushedDenormals {
  public:
#if defined(_M_X64) || defined(__x86_64__)
    FlushedDenormals()
      : m_previous(_mm_getcsr())
    {
      _mm_setcsr(m_previous | 0x8040);
    }

    ~FlushedDenormals()
    {
      _mm_setcsr(m_previous);
    }

  private:
    unsigned int m_previous;
#endif
  };

  class AudioSpatialTest : public AudioTest {
  protected:
    void SetUp() override
    {
      AudioTest::SetUp();
      m_engine.setListener(glm::vec3(0.0f), ahead, up);
    }

    Level levelOf(const VoiceParams& params)
    {
      const VoiceId voice = m_engine.play(m_tone, params);
      const Level level = measure(m_engine);
      m_engine.stop(voice);
      return level;
    }
  };
}

TEST_F(AudioSpatialTest, ASoundOnTheListenersRightIsLouderInTheRightChannel)
{
  const Level right = levelOf(spatialAt(screenRight * 3.0f));
  const Level left = levelOf(spatialAt(screenRight * -3.0f));

  EXPECT_GT(right.right, right.left * 2.0f);
  EXPECT_GT(left.left, left.right * 2.0f);
}

TEST_F(AudioSpatialTest, TurningAroundSwapsTheChannels)
{
  ASSERT_TRUE(m_engine.play(m_tone, spatialAt(screenRight * 3.0f)));
  const Level before = measure(m_engine);

  m_engine.setListener(glm::vec3(0.0f), -ahead, up);
  const Level after = measure(m_engine);

  EXPECT_GT(before.right, before.left * 2.0f);
  EXPECT_GT(after.left, after.right * 2.0f);
}

TEST_F(AudioSpatialTest, ANonSpatialSoundIgnoresTheListener)
{
  m_engine.setListener(screenRight * 500.0f, -ahead, up);

  const Level level = levelOf(VoiceParams{ .position = screenRight * 3.0f });

  EXPECT_GT(level.left, 0.1f);
  EXPECT_NEAR(level.left, level.right, 1.0e-4f);
}

TEST_F(AudioSpatialTest, ANearSoundIsLouderThanAFarOne)
{
  EXPECT_GT(levelOf(spatialAt(ahead * 3.0f)).left, levelOf(spatialAt(ahead * 15.0f)).left * 2.0f);
}

TEST_F(AudioSpatialTest, TheMixFollowsTheAttenuationFormula)
{
  const float full = levelOf(spatialAt(ahead * 2.0f, 2.0f, 12.0f)).left;
  ASSERT_GT(full, 0.05f);

  for (const float distance : { 4.0f, 7.0f, 11.0f })
  {
    const float level = levelOf(spatialAt(ahead * distance, 2.0f, 12.0f)).left;
    EXPECT_NEAR(level / full, audioAttenuation(distance, 2.0f, 12.0f), 0.01f) << distance;
  }
}

TEST_F(AudioSpatialTest, ASoundBeyondItsMaxDistanceIsSilent)
{
  EXPECT_GT(levelOf(spatialAt(ahead * 9.0f, 1.0f, 10.0f)).left, 0.001f);
  EXPECT_LT(levelOf(spatialAt(ahead * 10.0f, 1.0f, 10.0f)).left, silence);
  EXPECT_LT(levelOf(spatialAt(ahead * 100.0f, 1.0f, 10.0f)).left, silence);
}

TEST_F(AudioSpatialTest, EqualMinAndMaxDistancesStillCutTheSoundOff)
{
  EXPECT_GT(levelOf(spatialAt(ahead * 4.0f, 5.0f, 5.0f)).left, 0.05f);
  EXPECT_LT(levelOf(spatialAt(ahead * 6.0f, 5.0f, 5.0f)).left, silence);
}

TEST_F(AudioSpatialTest, ZeroDistancesStillCutTheSoundOffOnADeviceThread)
{
  const FlushedDenormals flushed;

  EXPECT_GT(levelOf(spatialAt(glm::vec3(0.0f), 0.0f, 0.0f)).left, 0.05f);
  EXPECT_LT(levelOf(spatialAt(ahead * 3.0f, 0.0f, 0.0f)).left, silence);
}

TEST_F(AudioSpatialTest, UpdateMovesAVoice)
{
  const VoiceId voice = m_engine.play(m_tone, spatialAt(screenRight * 3.0f));
  const Level before = measure(m_engine);

  m_engine.update(voice, spatialAt(screenRight * -3.0f));
  const Level after = measure(m_engine);

  EXPECT_GT(before.right, before.left);
  EXPECT_GT(after.left, after.right);
}

TEST_F(AudioSpatialTest, UpdateRaisesAndLowersBothDistances)
{
  const VoiceId voice = m_engine.play(m_tone, spatialAt(ahead * 30.0f, 1.0f, 2.0f));
  EXPECT_LT(measure(m_engine).left, silence);

  m_engine.update(voice, spatialAt(ahead * 30.0f, 40.0f, 50.0f));
  EXPECT_GT(measure(m_engine).left, 0.05f);

  m_engine.update(voice, spatialAt(ahead * 30.0f, 1.0f, 2.0f));
  EXPECT_LT(measure(m_engine).left, silence);
}

TEST_F(AudioSpatialTest, DegenerateListenerVectorsAreIgnored)
{
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  ASSERT_TRUE(m_engine.play(m_tone, spatialAt(screenRight * 3.0f)));
  const auto expectUnmoved = [this](const glm::vec3& position, const glm::vec3& forward, const glm::vec3& newUp)
  {
    m_engine.setListener(position, forward, newUp);
    const Level level = measure(m_engine);
    EXPECT_GT(level.right, level.left * 2.0f);
  };

  expectUnmoved(glm::vec3(notANumber), ahead, up);
  expectUnmoved(glm::vec3(std::numeric_limits<float>::infinity()), ahead, up);
  expectUnmoved(glm::vec3(0.0f), glm::vec3(0.0f), up);
  expectUnmoved(glm::vec3(0.0f), glm::vec3(notANumber), up);
  expectUnmoved(glm::vec3(0.0f), -ahead, glm::vec3(0.0f));
  // Accepting a parallel pair would put the sound on the left.
  expectUnmoved(glm::vec3(0.0f), -ahead, -ahead);

  m_engine.setListener(glm::vec3(0.0f), -ahead, up);
  const Level turned = measure(m_engine);
  EXPECT_GT(turned.left, turned.right * 2.0f);
}

TEST_F(AudioSpatialTest, HugeAndTinyListenerVectorsStillTurnIt)
{
  ASSERT_TRUE(m_engine.play(m_tone, spatialAt(screenRight * 3.0f)));

  m_engine.setListener(glm::vec3(0.0f), -ahead * 1.0e20f, up * 1.0e20f);
  const Level huge = measure(m_engine);
  m_engine.setListener(glm::vec3(0.0f), ahead * 1.0e-30f, up * 1.0e-30f);
  const Level tiny = measure(m_engine);

  EXPECT_GT(huge.left, huge.right * 2.0f);
  EXPECT_GT(tiny.right, tiny.left * 2.0f);
}
