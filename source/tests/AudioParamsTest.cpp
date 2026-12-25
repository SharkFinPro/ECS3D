#include <AudioAttenuation.h>
#include <VoiceParams.h>
#include <gtest/gtest.h>

#include <limits>

TEST(AudioAttenuationTest, IsFullInsideMinSilentAtMaxAndLinearBetween)
{
  EXPECT_FLOAT_EQ(audioAttenuation(0.0f, 2.0f, 12.0f), 1.0f);
  EXPECT_FLOAT_EQ(audioAttenuation(2.0f, 2.0f, 12.0f), 1.0f);
  EXPECT_NEAR(audioAttenuation(7.0f, 2.0f, 12.0f), 0.5f, 1.0e-6f);
  EXPECT_FLOAT_EQ(audioAttenuation(12.0f, 2.0f, 12.0f), 0.0f);
  EXPECT_FLOAT_EQ(audioAttenuation(1000.0f, 2.0f, 12.0f), 0.0f);
}

TEST(AudioAttenuationTest, HandlesEqualDistancesAndNonFiniteInput)
{
  EXPECT_FLOAT_EQ(audioAttenuation(5.0f, 5.0f, 5.0f), 1.0f);
  EXPECT_FLOAT_EQ(audioAttenuation(5.001f, 5.0f, 5.0f), 0.0f);
  EXPECT_FLOAT_EQ(audioAttenuation(std::numeric_limits<float>::quiet_NaN(), 1.0f, 2.0f), 0.0f);
  EXPECT_FLOAT_EQ(audioAttenuation(std::numeric_limits<float>::infinity(), 1.0f, 2.0f), 0.0f);
}

TEST(VoiceParamsTest, SanitizingClampsAndReplacesNonFiniteValues)
{
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  VoiceParams params;
  params.gain = -1.0f;
  params.pitch = 0.0f;
  params.position = { notANumber, 3.0f, -2.0e12f };
  params.minDistance = 10.0f;
  params.maxDistance = 2.0f;

  const VoiceParams clamped = sanitizeVoiceParams(params);
  params.gain = notANumber;
  params.pitch = 1.0e6f;
  params.minDistance = -4.0f;
  params.maxDistance = notANumber;
  const VoiceParams replaced = sanitizeVoiceParams(params);

  EXPECT_FLOAT_EQ(clamped.gain, 0.0f);
  EXPECT_FLOAT_EQ(clamped.pitch, audioLimits::minPitch);
  EXPECT_EQ(clamped.position, glm::vec3(0.0f, 3.0f, -audioLimits::maxCoordinate));
  EXPECT_FLOAT_EQ(clamped.maxDistance, 10.0f);
  EXPECT_FLOAT_EQ(replaced.gain, 1.0f);
  EXPECT_FLOAT_EQ(replaced.pitch, audioLimits::maxPitch);
  EXPECT_FLOAT_EQ(replaced.minDistance, 0.0f);
  EXPECT_FLOAT_EQ(replaced.maxDistance, 50.0f);
}

TEST(VoiceParamsTest, SanitizingCapsTheTopAndKeepsTheFlags)
{
  VoiceParams params;
  params.gain = 100.0f;
  params.looping = true;
  params.spatial = true;
  params.position = { 2.0e12f, 0.0f, 0.0f };
  params.minDistance = 3.0e12f;
  params.maxDistance = 4.0e12f;

  const VoiceParams capped = sanitizeVoiceParams(params);
  const VoiceParams plain = sanitizeVoiceParams(VoiceParams{});

  EXPECT_FLOAT_EQ(capped.gain, audioLimits::maxGain);
  EXPECT_FLOAT_EQ(capped.position.x, audioLimits::maxCoordinate);
  EXPECT_FLOAT_EQ(capped.minDistance, audioLimits::maxCoordinate);
  EXPECT_FLOAT_EQ(capped.maxDistance, audioLimits::maxCoordinate);
  EXPECT_TRUE(capped.looping);
  EXPECT_TRUE(capped.spatial);
  EXPECT_FALSE(plain.looping);
  EXPECT_FALSE(plain.spatial);
}
