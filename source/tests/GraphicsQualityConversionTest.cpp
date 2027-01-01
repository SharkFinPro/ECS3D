#include <gtest/gtest.h>

#include "GraphicsQualityConversion.h"

namespace {
  namespace graphics = graphicsQualitySettings;
  using graphics::GraphicsQuality;
  using graphics::Preset;

  [[nodiscard]] GraphicsQuality presetGraphics(const Preset preset)
  {
    return graphics::presetValues(preset).graphics;
  }
}

TEST(GraphicsQualityConversion, TheDefaultsAreTheRenderersOwn)
{
  const vke::EngineConfig::Rendering renderer;
  vke::EngineConfig::Rendering set;
  setGraphicsQuality(set, {});

  // Projects are authored and converted for linear light.
  EXPECT_EQ(set.lightingSpace, vke::LightingSpace::linear);

  EXPECT_EQ(set.multisampling, renderer.multisampling);
  EXPECT_EQ(set.sortParticles, renderer.sortParticles);
  EXPECT_EQ(set.lightingDetail, renderer.lightingDetail);
  EXPECT_EQ(set.shadowMapLimits.pointLights, renderer.shadowMapLimits.pointLights);
  EXPECT_EQ(set.shadowMapLimits.spotLights, renderer.shadowMapLimits.spotLights);
  EXPECT_EQ(set.shadowMapLimits.directionalLights, renderer.shadowMapLimits.directionalLights);
  EXPECT_EQ(set.shadowQuality.pointMapSize, renderer.shadowQuality.pointMapSize);
  EXPECT_EQ(set.shadowQuality.spotMapSize, renderer.shadowQuality.spotMapSize);
  EXPECT_EQ(set.shadowQuality.directionalMapSize, renderer.shadowQuality.directionalMapSize);
  EXPECT_EQ(set.shadowQuality.maxCascades, renderer.shadowQuality.maxCascades);
  EXPECT_EQ(set.shadowQuality.filterSamples, renderer.shadowQuality.filterSamples);
  EXPECT_FLOAT_EQ(set.shadowQuality.minCasterTexels, renderer.shadowQuality.minCasterTexels);
  EXPECT_EQ(toRenderResolution({}), vke::RenderResolution {});
  EXPECT_TRUE(drawsDirectionalShadows({}));
  EXPECT_EQ(toRenderLimits({}), RenderLimits {});
}

TEST(GraphicsQualityConversion, LowReachesEveryControl)
{
  const auto low = presetGraphics(Preset::low);
  vke::EngineConfig::Rendering set;
  setGraphicsQuality(set, low);

  EXPECT_EQ(set.multisampling, vke::Multisampling::off);
  EXPECT_FALSE(set.sortParticles);
  EXPECT_EQ(set.lightingDetail, vke::LightingDetail::noSpecular);
  EXPECT_EQ(set.shadowMapLimits.pointLights, 0u);
  EXPECT_EQ(set.shadowMapLimits.spotLights, 0u);
  EXPECT_EQ(set.shadowMapLimits.directionalLights, 4u);
  EXPECT_EQ(set.shadowQuality.directionalMapSize, 1024u);
  EXPECT_EQ(set.lightingSpace, vke::LightingSpace::linear);
  EXPECT_EQ(set.shadowQuality.maxCascades, 2u);
  EXPECT_EQ(set.shadowQuality.filterSamples, 1u);
  EXPECT_FLOAT_EQ(set.shadowQuality.minCasterTexels, 4.0f);
  EXPECT_EQ(toRenderResolution(low), (vke::RenderResolution { .targetHeight = 720 }));

  const auto limits = toRenderLimits(low);
  EXPECT_EQ(limits.shadows, ShadowCasters::directional);
  EXPECT_FLOAT_EQ(limits.maxShadowDistance, 60.0f);
  EXPECT_TRUE(limits.fog);
  EXPECT_TRUE(limits.lowDetailFog);
  EXPECT_FLOAT_EQ(limits.particleAmount, 0.5f);
  EXPECT_FLOAT_EQ(limits.particleDistance, 100.0f);
}

TEST(GraphicsQualityConversion, MinimalLeavesNoShadowMapFogOrParticles)
{
  const auto minimal = presetGraphics(Preset::minimal);

  const auto maps = toShadowMapLimits(minimal);
  EXPECT_EQ(maps.pointLights, 0u);
  EXPECT_EQ(maps.spotLights, 0u);
  EXPECT_EQ(maps.directionalLights, 0u);
  EXPECT_FALSE(drawsDirectionalShadows(minimal));
  EXPECT_TRUE(vke::isValidShadowQuality(toShadowQuality(minimal), 4096, 4096));

  const auto limits = toRenderLimits(minimal);
  EXPECT_EQ(limits.shadows, ShadowCasters::none);
  EXPECT_FALSE(limits.fog);
  EXPECT_FLOAT_EQ(limits.particleAmount, 0.0f);
}

TEST(GraphicsQualityConversion, PointAndSpotMapsNeverPass1024)
{
  GraphicsQuality values;

  for (const int size : graphics::shadowMapSizes)
  {
    values.shadowMapSize = size;
    const auto quality = toShadowQuality(values);
    const auto expected = static_cast<uint32_t>(size > 1024 ? 1024 : size);

    EXPECT_EQ(quality.pointMapSize, expected);
    EXPECT_EQ(quality.spotMapSize, expected);
    EXPECT_EQ(quality.directionalMapSize, static_cast<uint32_t>(size));
    EXPECT_TRUE(vke::isValidShadowQuality(quality, 4096, 4096));
  }
}

TEST(GraphicsQualityConversion, ShadowsOffLeavesNoMapOfAnyKind)
{
  GraphicsQuality values;
  values.shadows = graphics::Shadows::off;

  const auto maps = toShadowMapLimits(values);
  EXPECT_EQ(vke::countOf(maps), 0u);
  EXPECT_FALSE(drawsDirectionalShadows(values));
  EXPECT_EQ(toRenderLimits(values).shadows, ShadowCasters::none);

  values.shadows = graphics::Shadows::all;
  values.maxShadowedLights = 5;
  EXPECT_EQ(toShadowMapLimits(values).pointLights, 5u);
  EXPECT_EQ(toShadowMapLimits(values).spotLights, 5u);
}

TEST(GraphicsQualityConversion, ResolutionReadsOnlyTheFieldOfItsMode)
{
  GraphicsQuality values;
  values.renderScale = 75;
  values.targetHeight = 900;

  EXPECT_FLOAT_EQ(toRenderResolution(values).scale, 0.75f);
  EXPECT_EQ(toRenderResolution(values).targetHeight, 0u);

  values.resolutionMode = graphics::ResolutionMode::target;
  EXPECT_EQ(toRenderResolution(values), (vke::RenderResolution { .targetHeight = 900 }));
  EXPECT_TRUE(vke::isValidRenderResolution(toRenderResolution(values)));
}

TEST(GraphicsQualityConversion, EveryChoiceOfMultisamplingAndFogMaps)
{
  GraphicsQuality values;
  const auto multisampling = [&values](const graphics::Multisampling choice) {
    values.multisampling = choice;
    return toMultisampling(values);
  };

  EXPECT_EQ(multisampling(graphics::Multisampling::automatic), vke::Multisampling::automatic);
  EXPECT_EQ(multisampling(graphics::Multisampling::off), vke::Multisampling::off);
  EXPECT_EQ(multisampling(graphics::Multisampling::x2), vke::Multisampling::x2);
  EXPECT_EQ(multisampling(graphics::Multisampling::x4), vke::Multisampling::x4);
  EXPECT_EQ(multisampling(graphics::Multisampling::x8), vke::Multisampling::x8);

  values.fog = graphics::Fog::off;
  EXPECT_FALSE(toRenderLimits(values).fog);
  values.fog = graphics::Fog::full;
  EXPECT_TRUE(toRenderLimits(values).fog);
  EXPECT_FALSE(toRenderLimits(values).lowDetailFog);
}
