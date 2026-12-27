#include <gtest/gtest.h>

#include "FogConversion.h"

#include <objects/components/Environment.h>
#include <limits>

TEST(FogConversion, CarriesEveryField)
{
  const vke::FogSettings settings = toRendererFog({
    .color = { 0.1f, 0.2f, 0.3f },
    .density = 0.004f,
    .heightFalloff = 0.05f,
    .baseHeight = -3.0f,
    .anisotropy = -0.4f,
    .maxDistance = 250.0f,
    .ambientIntensity = 1.5f
  });

  EXPECT_TRUE(settings.enabled);
  EXPECT_EQ(settings.albedo[0], 0.1f);
  EXPECT_EQ(settings.albedo[1], 0.2f);
  EXPECT_EQ(settings.albedo[2], 0.3f);
  EXPECT_EQ(settings.density, 0.004f);
  EXPECT_EQ(settings.heightFalloff, 0.05f);
  EXPECT_EQ(settings.baseHeight, -3.0f);
  EXPECT_EQ(settings.anisotropy, -0.4f);
  EXPECT_EQ(settings.maxDistance, 250.0f);
  EXPECT_EQ(settings.ambientIntensity, 1.5f);
}

TEST(FogConversion, ZeroDensityIsOff)
{
  const vke::FogSettings settings = toRendererFog(Environment().getFog());

  EXPECT_FALSE(settings.enabled);
  EXPECT_FALSE(vke::fogActive(settings));
  EXPECT_TRUE(vke::isValidFogSettings(settings));
}

TEST(FogConversion, TheComponentsExtremesPassTheEngineCheck)
{
  for (const float number : { -std::numeric_limits<float>::max(), 0.0f, std::numeric_limits<float>::denorm_min(),
                              std::numeric_limits<float>::max() })
  {
    Environment environment;
    environment.setFog({
      .color = glm::vec3(number),
      .density = number,
      .heightFalloff = number,
      .baseHeight = number,
      .anisotropy = number,
      .maxDistance = number,
      .ambientIntensity = number
    });

    EXPECT_TRUE(vke::isValidFogSettings(toRendererFog(environment.getFog()))) << number;
  }
}
