#include <gtest/gtest.h>

#include "FogConversion.h"
#include "RenderLimits.h"

#include <objects/components/Environment.h>
#include <limits>

TEST(RenderLimitsTest, TheDefaultsCapNothing)
{
  const RenderLimits limits;

  for (const auto type : { LightType::point, LightType::spot, LightType::directional })
  {
    EXPECT_TRUE(limitedCastsShadows(limits, type, true));
    EXPECT_FALSE(limitedCastsShadows(limits, type, false));
  }

  EXPECT_FLOAT_EQ(limitedShadowDistance(limits, 700.0f), 700.0f);
  EXPECT_TRUE(limits.fog);
  EXPECT_FALSE(limits.lowDetailFog);
  EXPECT_FLOAT_EQ(limits.particleAmount, 1.0f);
  EXPECT_FLOAT_EQ(limits.particleDistance, 0.0f);
}

TEST(RenderLimitsTest, ShadowCastersSelectTheLightKinds)
{
  RenderLimits limits;
  limits.shadows = ShadowCasters::directional;

  EXPECT_TRUE(limitedCastsShadows(limits, LightType::directional, true));
  EXPECT_FALSE(limitedCastsShadows(limits, LightType::point, true));
  EXPECT_FALSE(limitedCastsShadows(limits, LightType::spot, true));
  EXPECT_FALSE(limitedCastsShadows(limits, LightType::directional, false));

  limits.shadows = ShadowCasters::none;

  for (const auto type : { LightType::point, LightType::spot, LightType::directional })
  {
    EXPECT_FALSE(limitedCastsShadows(limits, type, true));
  }
}

TEST(RenderLimitsTest, TheShadowDistanceOnlyShortens)
{
  RenderLimits limits;
  limits.maxShadowDistance = 60.0f;

  EXPECT_FLOAT_EQ(limitedShadowDistance(limits, 700.0f), 60.0f);
  EXPECT_FLOAT_EQ(limitedShadowDistance(limits, 25.0f), 25.0f);
}

TEST(RenderLimitsTest, TheParticleAmountIsAShare)
{
  EXPECT_FLOAT_EQ(limitedParticleAmount(0.25f), 0.25f);
  EXPECT_FLOAT_EQ(limitedParticleAmount(-1.0f), 0.0f);
  EXPECT_FLOAT_EQ(limitedParticleAmount(3.0f), 1.0f);
  EXPECT_FLOAT_EQ(limitedParticleAmount(std::numeric_limits<float>::quiet_NaN()), 1.0f);
}

TEST(RenderLimitsTest, FogNeedsAnEnvironmentAndPermission)
{
  Environment environment;
  auto fog = environment.getFog();
  fog.density = 0.5f;
  environment.setFog(fog);

  RenderLimits limits;
  EXPECT_TRUE(viewFog(&environment, limits).enabled);
  EXPECT_FLOAT_EQ(viewFog(&environment, limits).density, 0.5f);
  EXPECT_EQ(viewFog(&environment, limits).detail, vke::FogDetail::full);
  EXPECT_FALSE(viewFog(nullptr, limits).enabled);

  limits.lowDetailFog = true;
  EXPECT_EQ(viewFog(&environment, limits).detail, vke::FogDetail::low);
  EXPECT_FLOAT_EQ(viewFog(&environment, limits).density, 0.5f);

  limits.fog = false;
  EXPECT_FALSE(viewFog(&environment, limits).enabled);
}
