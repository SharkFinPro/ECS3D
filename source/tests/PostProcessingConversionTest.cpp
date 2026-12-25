#include <gtest/gtest.h>

#include "PostProcessingConversion.h"

#include <limits>

namespace {
  namespace post = postProcessingSettings;
}

TEST(PostProcessingConversion, DefaultsAreTheEnginesDefaults)
{
  const vke::PostProcessSettings settings = toPostProcessSettings({});

  EXPECT_EQ(settings.tonemap, vke::TonemapOperator::clamp);
  EXPECT_EQ(settings.exposure.mode, vke::ExposureMode::manual);
  EXPECT_EQ(settings.exposure.exposureEv, 0.0f);
  EXPECT_FALSE(vke::taaActive(settings.taa));
  EXPECT_FALSE(vke::bloomActive(settings.bloom));
  EXPECT_FALSE(vke::velocityWanted(settings));
}

TEST(PostProcessingConversion, CarriesEveryField)
{
  const vke::PostProcessSettings settings = toPostProcessSettings({
    .taa = true,
    .taaCurrentWeight = 0.25f,
    .toneMap = post::ToneMap::khronosPbrNeutral,
    .autoExposure = true,
    .exposureEv = 2.0f,
    .bloom = true,
    .bloomIntensity = 0.5f,
    .bloomThreshold = 3.0f
  });

  EXPECT_TRUE(settings.taa.enabled);
  EXPECT_EQ(settings.taa.currentWeight, 0.25f);
  EXPECT_EQ(settings.tonemap, vke::TonemapOperator::khronosPbrNeutral);
  EXPECT_EQ(settings.exposure.mode, vke::ExposureMode::automatic);
  EXPECT_EQ(settings.exposure.exposureEv, 2.0f);
  EXPECT_TRUE(settings.bloom.enabled);
  EXPECT_EQ(settings.bloom.intensity, 0.5f);
  EXPECT_EQ(settings.bloom.threshold, 3.0f);
}

TEST(PostProcessingConversion, EveryResultPassesTheEngineCheck)
{
  const float numbers[] = {
    -std::numeric_limits<float>::infinity(), -1e30f, -1.0f, 0.0f, 0.02f, 0.5f, 1.0f, 65.0f, 1e30f,
    std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()
  };

  for (const float number : numbers)
  {
    for (int toneMap = -1; toneMap <= 4; ++toneMap)
    {
      const auto settings = toPostProcessSettings({
        .taa = true,
        .taaCurrentWeight = number,
        .toneMap = static_cast<post::ToneMap>(toneMap),
        .autoExposure = true,
        .exposureEv = number,
        .bloom = true,
        .bloomIntensity = number,
        .bloomThreshold = number
      });

      EXPECT_TRUE(vke::isValidPostProcessSettings(settings)) << number << " " << toneMap;
    }
  }
}
