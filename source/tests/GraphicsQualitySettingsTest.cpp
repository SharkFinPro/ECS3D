#include <gtest/gtest.h>

#include "FramePacingSettings.h"
#include "GraphicsQualitySettings.h"
#include "PostProcessingSettings.h"
#include "RenderingSettings.h"
#include "SettingsStore.h"

#include <array>
#include <filesystem>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

namespace {
  namespace graphics = graphicsQualitySettings;
  using graphics::GraphicsQuality;
  using graphics::Preset;
  using graphics::Quality;

  class GraphicsQualitySettings : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();

      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
      std::filesystem::create_directories(m_directory, error);

      m_file = m_directory / "settings.json";
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
  };

  // Every field away from its default.
  const GraphicsQuality changedQuality {
    .resolutionMode = graphics::ResolutionMode::target,
    .renderScale = 75,
    .targetHeight = 1440,
    .multisampling = graphics::Multisampling::x4,
    .shadows = graphics::Shadows::directional,
    .shadowMapSize = 512,
    .cascades = 1,
    .maxShadowDistance = 250.0f,
    .maxShadowedLights = 0,
    .shadowSamples = 4,
    .smallShadows = false,
    .specular = false,
    .fog = graphics::Fog::off,
    .bloom = false,
    .temporalAntiAliasing = false,
    .particleAmount = 0,
    .particleDistance = 40.0f,
    .sortParticles = false
  };

  // Every setting of either app that a preset leaves alone.
  [[nodiscard]] std::vector<const char*> keysNoPresetCovers()
  {
    std::vector<const char*> keys { renderingSettings::editorKey, renderingSettings::clientKey };

    for (const auto& pacing : { framePacingSettings::editorKeys, framePacingSettings::clientKeys })
    {
      keys.insert(keys.end(), { pacing.vsync, pacing.maxFps });
    }

    for (const auto& post : { postProcessingSettings::editorKeys, postProcessingSettings::clientKeys })
    {
      keys.insert(keys.end(), { post.taa, post.taaCurrentWeight, post.toneMap, post.autoExposure, post.exposureEv,
                                post.bloom, post.bloomIntensity, post.bloomThreshold });
    }

    return keys;
  }

  // Every covered field away from what every preset has.
  const Quality unlikeAnyPreset {
    changedQuality,
    { .levelOfDetail = false, .pixelError = 4.0f, .finestModelLevel = 2, .maxTextureSize = 4096,
      .compressTextures = false }
  };

  constexpr std::array presets { Preset::minimal, Preset::low, Preset::medium, Preset::high };
}

TEST_F(GraphicsQualitySettings, AnEmptyStoreReadsAsHigh)
{
  const SettingsStore settings(m_file);

  EXPECT_EQ(graphics::load(settings), GraphicsQuality {});
  EXPECT_EQ(graphics::loadQuality(settings), graphics::presetValues(Preset::high));
  EXPECT_EQ(graphics::presetOf(graphics::loadQuality(settings)), Preset::high);
}

TEST_F(GraphicsQualitySettings, RoundTripsThroughTheFileUnderItsKeys)
{
  {
    SettingsStore settings(m_file);
    graphics::save(settings, changedQuality);
  }

  const SettingsStore settings(m_file);

  EXPECT_EQ(graphics::load(settings), changedQuality);
  EXPECT_EQ(settings.get<std::string>("display.resolutionMode", ""), "target");
  EXPECT_EQ(settings.get<int>("display.renderScale", 0), 75);
  EXPECT_EQ(settings.get<int>("display.targetHeight", 0), 1440);
  EXPECT_EQ(settings.get<std::string>("display.multisampling", ""), "x4");
  EXPECT_EQ(settings.get<std::string>("display.shadows", ""), "directional");
  EXPECT_EQ(settings.get<int>("display.shadowMapSize", 0), 512);
  EXPECT_EQ(settings.get<int>("display.shadowCascades", 0), 1);
  EXPECT_FLOAT_EQ(settings.get<float>("display.maxShadowDistance", 0.0f), 250.0f);
  EXPECT_EQ(settings.get<int>("display.maxShadowedLights", -1), 0);
  EXPECT_EQ(settings.get<int>("display.shadowSamples", 0), 4);
  EXPECT_FALSE(settings.get<bool>("display.smallShadows", true));
  EXPECT_FALSE(settings.get<bool>("display.specular", true));
  EXPECT_EQ(settings.get<std::string>("display.fog", ""), "off");
  EXPECT_FALSE(settings.get<bool>("display.bloom", true));
  EXPECT_FALSE(settings.get<bool>("display.allowTemporalAntiAliasing", true));
  EXPECT_EQ(settings.get<int>("display.particleAmount", -1), 0);
  EXPECT_FLOAT_EQ(settings.get<float>("display.particleDistance", 0.0f), 40.0f);
  EXPECT_FALSE(settings.get<bool>("display.sortParticles", true));
}

TEST_F(GraphicsQualitySettings, ClampsNumbersIntoTheirRanges)
{
  SettingsStore settings(m_file);

  for (const auto* key : { graphics::renderScaleKey, graphics::cascadesKey, graphics::maxShadowDistanceKey,
                           graphics::maxShadowedLightsKey, graphics::particleDistanceKey })
  {
    settings.set(key, 1e300);
  }

  auto values = graphics::load(settings);
  EXPECT_EQ(values.renderScale, 100);
  EXPECT_EQ(values.cascades, 4);
  EXPECT_FLOAT_EQ(values.maxShadowDistance, 1000.0f);
  EXPECT_EQ(values.maxShadowedLights, 16);
  EXPECT_FLOAT_EQ(values.particleDistance, 1000.0f);

  settings.set(graphics::renderScaleKey, -1e300);
  settings.set(graphics::cascadesKey, 0);
  settings.set(graphics::maxShadowDistanceKey, 3.0);
  settings.set(graphics::maxShadowedLightsKey, -4);
  settings.set(graphics::particleDistanceKey, -20.0);

  values = graphics::load(settings);
  EXPECT_EQ(values.renderScale, 50);
  EXPECT_EQ(values.cascades, 1);
  EXPECT_FLOAT_EQ(values.maxShadowDistance, 10.0f);
  EXPECT_EQ(values.maxShadowedLights, 0);
  EXPECT_FLOAT_EQ(values.particleDistance, 0.0f);
}

TEST_F(GraphicsQualitySettings, NaNsUnsupportedChoicesAndMistypedValuesReadAsTheDefaults)
{
  SettingsStore settings(m_file);
  graphics::save(settings, changedQuality);

  for (const auto* key : { graphics::renderScaleKey, graphics::cascadesKey, graphics::maxShadowDistanceKey,
                           graphics::maxShadowedLightsKey, graphics::particleDistanceKey })
  {
    settings.set(key, std::numeric_limits<double>::quiet_NaN());
  }

  settings.set(graphics::targetHeightKey, 1e300);
  settings.set(graphics::shadowMapSizeKey, 1025);
  settings.set(graphics::shadowSamplesKey, 4.5);
  settings.set(graphics::particleAmountKey, 60);

  for (const auto* key : { graphics::resolutionModeKey, graphics::multisamplingKey, graphics::shadowsKey,
                           graphics::fogKey })
  {
    settings.set(key, std::string("ultra"));
  }

  for (const auto* key : { graphics::smallShadowsKey, graphics::specularKey, graphics::bloomKey,
                           graphics::temporalAntiAliasingKey, graphics::sortParticlesKey })
  {
    settings.set(key, std::string("false"));
  }

  EXPECT_EQ(graphics::load(settings), GraphicsQuality {});

  settings.set(graphics::fogKey, 1);
  settings.set(graphics::renderScaleKey, std::string("75"));

  EXPECT_EQ(graphics::load(settings), GraphicsQuality {});
}

TEST(GraphicsQualityClamp, RepairsValuesTheCodeSets)
{
  GraphicsQuality values;
  values.resolutionMode = static_cast<graphics::ResolutionMode>(9);
  values.multisampling = static_cast<graphics::Multisampling>(-1);
  values.shadows = static_cast<graphics::Shadows>(3);
  values.fog = static_cast<graphics::Fog>(3);
  values.renderScale = 10;
  values.targetHeight = 1000;
  values.shadowMapSize = 4096;
  values.cascades = 9;
  values.maxShadowDistance = std::numeric_limits<float>::quiet_NaN();
  values.maxShadowedLights = 99;
  values.shadowSamples = 2;
  values.particleAmount = 101;
  values.particleDistance = std::numeric_limits<float>::infinity();

  GraphicsQuality expected;
  expected.renderScale = 50;
  expected.particleDistance = 1000.0f;

  EXPECT_EQ(graphics::clamp(values), expected);
  EXPECT_EQ(graphics::clamp(changedQuality), changedQuality);
}

TEST_F(GraphicsQualitySettings, ChoosingAPresetWritesEveryCoveredValueAndNoOtherKey)
{
  for (const auto preset : presets)
  {
    SettingsStore settings(m_file);
    graphics::save(settings, unlikeAnyPreset);
    EXPECT_EQ(graphics::presetOf(graphics::loadQuality(settings)), Preset::custom);

    for (const auto* key : keysNoPresetCovers())
    {
      settings.set(key, std::string("untouched"));
    }

    graphics::save(settings, graphics::presetValues(preset));

    EXPECT_EQ(graphics::loadQuality(settings), graphics::presetValues(preset));
    for (const auto* key : keysNoPresetCovers())
    {
      EXPECT_EQ(settings.get<std::string>(key, ""), "untouched") << key;
    }
  }
}

TEST_F(GraphicsQualitySettings, APresetSurvivesTheFileAndAHandEditShowsCustom)
{
  for (const auto preset : presets)
  {
    {
      SettingsStore settings(m_file);
      graphics::save(settings, graphics::presetValues(preset));
    }

    SettingsStore settings(m_file);
    EXPECT_EQ(graphics::loadQuality(settings), graphics::presetValues(preset));
    EXPECT_EQ(graphics::presetOf(graphics::loadQuality(settings)), preset);

    settings.set(renderQualitySettings::pixelErrorKey, 3.5);
    EXPECT_EQ(graphics::presetOf(graphics::loadQuality(settings)), Preset::custom);
  }
}

TEST_F(GraphicsQualitySettings, AValueTheOldSliderSavedStillReadsAsHigh)
{
  SettingsStore settings(m_file);
  settings.set(renderQualitySettings::pixelErrorKey, 1.0043);

  EXPECT_EQ(graphics::presetOf(graphics::loadQuality(settings)), Preset::high);
}

TEST(GraphicsQualityPostProcessing, BloomIsOffWhereNotAllowedAndNeverTurnedOn)
{
  postProcessingSettings::PostProcessing on;
  on.bloom = true;
  on.taa = false;
  on.bloomIntensity = 0.5f;

  GraphicsQuality disallowed;
  disallowed.bloom = false;

  const auto limited = graphics::limitPostProcessing(on, disallowed);
  EXPECT_FALSE(limited.bloom);
  EXPECT_FLOAT_EQ(limited.bloomIntensity, 0.5f);
  EXPECT_TRUE(graphics::limitPostProcessing(on, GraphicsQuality {}).bloom);
  EXPECT_FALSE(graphics::limitPostProcessing({}, GraphicsQuality {}).bloom);
}

TEST(GraphicsQualityPostProcessing, TemporalAntiAliasingIsOffWhereNotAllowedAndNeverTurnedOn)
{
  GraphicsQuality disallowed;
  disallowed.temporalAntiAliasing = false;

  postProcessingSettings::PostProcessing values;
  values.taa = true;
  values.taaCurrentWeight = 0.3f;

  const auto limited = graphics::limitPostProcessing(values, disallowed);
  EXPECT_FALSE(limited.taa);
  EXPECT_FLOAT_EQ(limited.taaCurrentWeight, 0.3f);
  EXPECT_TRUE(graphics::limitPostProcessing(values, GraphicsQuality {}).taa);

  values.taa = false;
  EXPECT_FALSE(graphics::limitPostProcessing(values, GraphicsQuality {}).taa);
}

TEST(GraphicsQualityDescription, NamesEverySetting)
{
  EXPECT_EQ(graphics::describe({}),
            "graphics high: render scale 100%, multisampling automatic, specular on, fog full, bloom allowed, "
            "temporal anti-aliasing allowed, shadows all (map 2048, 4 cascades, distance from the scene, 16 lights, "
            "16 samples, small on), "
            "particles 100% (distance no limit, sorting on)");
  EXPECT_EQ(graphics::describe({ changedQuality, {} }),
            "graphics custom: target height 1440, multisampling x4, specular off, fog off, bloom off, "
            "temporal anti-aliasing off, shadows directional (map 512, 1 cascades, distance 250, 0 lights, "
            "4 samples, small off), "
            "particles 0% (distance 40, sorting off)");
}

TEST(GraphicsQualityClamp, SnapsADraggedRenderScaleToSteps)
{
  EXPECT_EQ(graphics::snapRenderScale(100), 100);
  EXPECT_EQ(graphics::snapRenderScale(73), 75);
  EXPECT_EQ(graphics::snapRenderScale(72), 70);
  EXPECT_EQ(graphics::snapRenderScale(1), 50);
  EXPECT_EQ(graphics::snapRenderScale(500), 100);
}
