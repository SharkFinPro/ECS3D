#include <gtest/gtest.h>

#include "GraphicsQualitySettings.h"
#include "SettingsStore.h"

#include <filesystem>
#include <limits>
#include <string>
#include <system_error>

namespace {
  namespace graphics = graphicsQualitySettings;
  using graphics::GraphicsQuality;
  using graphics::Preset;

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
    .particleAmount = 0,
    .particleDistance = 40.0f,
    .sortParticles = false
  };
}

TEST_F(GraphicsQualitySettings, AnEmptyStoreReadsAsHigh)
{
  const SettingsStore settings(m_file);

  EXPECT_EQ(graphics::load(settings), GraphicsQuality {});
  EXPECT_EQ(graphics::load(settings), graphics::presetValues(Preset::high));
  EXPECT_EQ(graphics::presetOf(graphics::load(settings)), Preset::high);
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
                           graphics::sortParticlesKey })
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

TEST(GraphicsQualityPresets, LowCapsEverythingItNames)
{
  const auto low = graphics::presetValues(Preset::low);

  EXPECT_EQ(low.resolutionMode, graphics::ResolutionMode::target);
  EXPECT_EQ(low.targetHeight, 720);
  EXPECT_EQ(low.multisampling, graphics::Multisampling::off);
  EXPECT_EQ(low.shadows, graphics::Shadows::directional);
  EXPECT_EQ(low.shadowMapSize, 1024);
  EXPECT_EQ(low.cascades, 2);
  EXPECT_FLOAT_EQ(low.maxShadowDistance, 60.0f);
  EXPECT_EQ(low.maxShadowedLights, 4);
  EXPECT_EQ(low.shadowSamples, 1);
  EXPECT_FALSE(low.smallShadows);
  EXPECT_FALSE(low.specular);
  EXPECT_EQ(low.fog, graphics::Fog::low);
  EXPECT_FALSE(low.bloom);
  EXPECT_EQ(low.particleAmount, 50);
  EXPECT_FLOAT_EQ(low.particleDistance, 100.0f);
  EXPECT_FALSE(low.sortParticles);
}

TEST(GraphicsQualityPresets, MediumSitsBetween)
{
  const auto medium = graphics::presetValues(Preset::medium);

  EXPECT_EQ(medium.resolutionMode, graphics::ResolutionMode::target);
  EXPECT_EQ(medium.targetHeight, 1080);
  EXPECT_EQ(medium.multisampling, graphics::Multisampling::automatic);
  EXPECT_EQ(medium.shadows, graphics::Shadows::all);
  EXPECT_EQ(medium.shadowMapSize, 1024);
  EXPECT_EQ(medium.cascades, 3);
  EXPECT_FLOAT_EQ(medium.maxShadowDistance, 120.0f);
  EXPECT_EQ(medium.maxShadowedLights, 8);
  EXPECT_EQ(medium.shadowSamples, 4);
  EXPECT_FALSE(medium.smallShadows);
  EXPECT_TRUE(medium.specular);
  EXPECT_EQ(medium.fog, graphics::Fog::low);
  EXPECT_TRUE(medium.bloom);
  EXPECT_EQ(medium.particleAmount, 100);
  EXPECT_FLOAT_EQ(medium.particleDistance, 0.0f);
  EXPECT_TRUE(medium.sortParticles);
}

TEST(GraphicsQualityPresets, AreRecognizedIgnoringTheUnreadResolution)
{
  for (const auto preset : { Preset::low, Preset::medium, Preset::high })
  {
    EXPECT_EQ(graphics::presetOf(graphics::presetValues(preset)), preset);
  }

  auto high = graphics::presetValues(Preset::high);
  high.targetHeight = 720;
  EXPECT_EQ(graphics::presetOf(high), Preset::high);
  high.renderScale = 90;
  EXPECT_EQ(graphics::presetOf(high), Preset::custom);

  auto low = graphics::presetValues(Preset::low);
  low.renderScale = 60;
  EXPECT_EQ(graphics::presetOf(low), Preset::low);
  low.targetHeight = 900;
  EXPECT_EQ(graphics::presetOf(low), Preset::custom);

  auto medium = graphics::presetValues(Preset::medium);
  medium.specular = false;
  EXPECT_EQ(graphics::presetOf(medium), Preset::custom);
  EXPECT_EQ(graphics::presetOf(changedQuality), Preset::custom);
  EXPECT_EQ(graphics::presetValues(Preset::custom), GraphicsQuality {});
}

TEST(GraphicsQualityBloom, IsOffWhereNotAllowedAndNeverTurnedOn)
{
  postProcessingSettings::PostProcessing on;
  on.bloom = true;
  on.bloomIntensity = 0.5f;

  GraphicsQuality disallowed;
  disallowed.bloom = false;

  const auto limited = graphics::limitBloom(on, disallowed);
  EXPECT_FALSE(limited.bloom);
  EXPECT_FLOAT_EQ(limited.bloomIntensity, 0.5f);
  EXPECT_TRUE(graphics::limitBloom(on, GraphicsQuality {}).bloom);
  EXPECT_FALSE(graphics::limitBloom({}, GraphicsQuality {}).bloom);
}

TEST(GraphicsQualityDescription, NamesEverySetting)
{
  EXPECT_EQ(graphics::describe({}),
            "graphics high: render scale 100%, multisampling automatic, specular on, fog full, bloom allowed, "
            "shadows all (map 2048, 4 cascades, distance from the scene, 16 lights, 16 samples, small on), "
            "particles 100% (distance no limit, sorting on)");
  EXPECT_EQ(graphics::describe(changedQuality),
            "graphics custom: target height 1440, multisampling x4, specular off, fog off, bloom off, "
            "shadows directional (map 512, 1 cascades, distance 250, 0 lights, 4 samples, small off), "
            "particles 0% (distance 40, sorting off)");
}
