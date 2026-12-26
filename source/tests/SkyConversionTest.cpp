#include <gtest/gtest.h>

#include "SkyConversion.h"

#include <objects/components/Environment.h>
#include <limits>

TEST(SkyConversion, TheDefaultSkyIsTheEnginesDefault)
{
  const vke::SkySettings settings = toRendererSky(Environment().getSky());
  const vke::SkySettings engine;

  EXPECT_EQ(settings.zenithColor, engine.zenithColor);
  EXPECT_EQ(settings.horizonColor, engine.horizonColor);
  EXPECT_EQ(settings.groundColor, engine.groundColor);
  EXPECT_EQ(settings.horizonFalloff, engine.horizonFalloff);
  EXPECT_EQ(settings.disc.enabled, engine.disc.enabled);
  EXPECT_EQ(settings.disc.direction, engine.disc.direction);
  EXPECT_EQ(settings.disc.color, engine.disc.color);
  EXPECT_EQ(settings.disc.angularRadiusDegrees, engine.disc.angularRadiusDegrees);
  EXPECT_EQ(settings.disc.glowIntensity, engine.disc.glowIntensity);
  EXPECT_EQ(settings.disc.glowFalloff, engine.disc.glowFalloff);
  EXPECT_EQ(settings.stars.enabled, engine.stars.enabled);
  EXPECT_EQ(settings.stars.intensity, engine.stars.intensity);
  EXPECT_EQ(settings.stars.density, engine.stars.density);
}

TEST(SkyConversion, CarriesEveryField)
{
  const vke::SkySettings settings = toRendererSky({
    .zenithColor = { 0.1f, 0.2f, 0.3f },
    .horizonColor = { 0.4f, 0.5f, 0.6f },
    .groundColor = { 0.7f, 0.8f, 0.9f },
    .horizonFalloff = 3.0f,
    .discDirection = { 1.0f, 2.0f, 3.0f },
    .discColor = { 1.5f, 2.5f, 3.5f },
    .discRadius = 4.0f,
    .discGlow = 1.25f,
    .discGlowFalloff = 50.0f,
    .starIntensity = 0.75f,
    .starDensity = 0.5f
  });

  EXPECT_EQ(settings.zenithColor, glm::vec3(0.1f, 0.2f, 0.3f));
  EXPECT_EQ(settings.horizonColor, glm::vec3(0.4f, 0.5f, 0.6f));
  EXPECT_EQ(settings.groundColor, glm::vec3(0.7f, 0.8f, 0.9f));
  EXPECT_EQ(settings.horizonFalloff, 3.0f);
  EXPECT_TRUE(settings.disc.enabled);
  EXPECT_EQ(settings.disc.direction, glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(settings.disc.color, glm::vec3(1.5f, 2.5f, 3.5f));
  EXPECT_EQ(settings.disc.angularRadiusDegrees, 4.0f);
  EXPECT_EQ(settings.disc.glowIntensity, 1.25f);
  EXPECT_EQ(settings.disc.glowFalloff, 50.0f);
  EXPECT_TRUE(settings.stars.enabled);
  EXPECT_EQ(settings.stars.intensity, 0.75f);
  EXPECT_EQ(settings.stars.density, 0.5f);
}

TEST(SkyConversion, TheComponentsExtremesPassTheEngineCheck)
{
  for (const float number : { -std::numeric_limits<float>::max(), 0.0f, std::numeric_limits<float>::denorm_min(),
                              std::numeric_limits<float>::max() })
  {
    Environment environment;
    environment.setSky({
      .zenithColor = glm::vec3(number),
      .horizonColor = glm::vec3(number),
      .groundColor = glm::vec3(number),
      .horizonFalloff = number,
      .discDirection = glm::vec3(number),
      .discColor = glm::vec3(number),
      .discRadius = number,
      .discGlow = number,
      .discGlowFalloff = number,
      .starIntensity = number,
      .starDensity = number
    });

    EXPECT_TRUE(vke::isValidSkySettings(toRendererSky(environment.getSky()))) << number;
  }
}
