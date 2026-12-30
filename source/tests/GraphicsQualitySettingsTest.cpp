#include <gtest/gtest.h>

#include "FramePacingSettings.h"
#include "GraphicsQualitySettings.h"
#include "PostProcessingSettings.h"
#include "RenderingSettings.h"
#include "SettingsStore.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

namespace {
  namespace graphics = graphicsQualitySettings;
  using graphics::GraphicsQuality;
  using graphics::Preset;
  using graphics::Quality;
  using renderQualitySettings::RenderQuality;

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

  [[nodiscard]] Preset presetOfGraphics(const GraphicsQuality& values)
  {
    return graphics::presetOf({ values, {} });
  }

  // Fails to compile when a field is added, so the lists below cannot fall behind.
  [[maybe_unused]] void countsEveryField()
  {
    [[maybe_unused]] const auto [mode, scale, height, multisampling, shadows, mapSize, cascades, distance, lights,
                                 samples, small, specular, fog, bloom, temporal, amount, particleDistance, sorting] =
      GraphicsQuality {};
    [[maybe_unused]] const auto [detail, error, level, textureSize, compression] = RenderQuality {};
  }

  constexpr std::size_t coveredFields = 18 + 5;

  template<typename Value, typename Other>
  void flip(Value& value, const Value first, const Other second)
  {
    value = value == first ? static_cast<Value>(second) : first;
  }

  // One change to each covered field, to a value the preset does not have. Of the two resolution fields the one the
  // preset's mode reads is changed.
  [[nodiscard]] std::vector<std::function<void(Quality&)>> fieldChanges()
  {
    return {
      [](Quality& q) {
        flip(q.graphics.resolutionMode, graphics::ResolutionMode::scale, graphics::ResolutionMode::target);
      },
      [](Quality& q) {
        if (q.graphics.resolutionMode == graphics::ResolutionMode::scale)
        {
          flip(q.graphics.renderScale, 75, 100);
        }
        else
        {
          q.graphics.resolutionMode = graphics::ResolutionMode::scale;
          q.graphics.renderScale = 75;
        }
      },
      [](Quality& q) {
        q.graphics.resolutionMode = graphics::ResolutionMode::target;
        flip(q.graphics.targetHeight, 900, 1440);
      },
      [](Quality& q) {
        flip(q.graphics.multisampling, graphics::Multisampling::x2, graphics::Multisampling::x4);
      },
      [](Quality& q) { flip(q.graphics.shadows, graphics::Shadows::off, graphics::Shadows::all); },
      [](Quality& q) { flip(q.graphics.shadowMapSize, 512, 1024); },
      [](Quality& q) { flip(q.graphics.cascades, 1, 4); },
      [](Quality& q) { flip(q.graphics.maxShadowDistance, 500.0f, 600.0f); },
      [](Quality& q) { flip(q.graphics.maxShadowedLights, 2, 3); },
      [](Quality& q) { flip(q.graphics.shadowSamples, 4, 16); },
      [](Quality& q) { q.graphics.smallShadows = !q.graphics.smallShadows; },
      [](Quality& q) { q.graphics.specular = !q.graphics.specular; },
      [](Quality& q) { flip(q.graphics.fog, graphics::Fog::off, graphics::Fog::full); },
      [](Quality& q) { q.graphics.bloom = !q.graphics.bloom; },
      [](Quality& q) { q.graphics.temporalAntiAliasing = !q.graphics.temporalAntiAliasing; },
      [](Quality& q) { flip(q.graphics.particleAmount, 25, 0); },
      [](Quality& q) { flip(q.graphics.particleDistance, 500.0f, 600.0f); },
      [](Quality& q) { q.graphics.sortParticles = !q.graphics.sortParticles; },
      [](Quality& q) { q.models.levelOfDetail = !q.models.levelOfDetail; },
      [](Quality& q) { flip(q.models.pixelError, 4.0f, 5.0f); },
      [](Quality& q) { flip(q.models.finestModelLevel, 1, 2); },
      [](Quality& q) { flip(q.models.maxTextureSize, 4096, 0); },
      [](Quality& q) { q.models.compressTextures = !q.models.compressTextures; }
    };
  }

  using Restore = std::function<void(Quality&, const Quality&)>;

  template<typename... Members>
  [[nodiscard]] Restore graphicsFields(Members... members)
  {
    return [=](Quality& values, const Quality& from) { ((values.graphics.*members = from.graphics.*members), ...); };
  }

  template<typename Member>
  [[nodiscard]] Restore modelField(Member member)
  {
    return [=](Quality& values, const Quality& from) { values.models.*member = from.models.*member; };
  }

  // Puts back what the change of the same index touched, and nothing else.
  [[nodiscard]] std::vector<Restore> fieldRestores()
  {
    using G = GraphicsQuality;
    using M = RenderQuality;

    return {
      graphicsFields(&G::resolutionMode), graphicsFields(&G::resolutionMode, &G::renderScale),
      graphicsFields(&G::resolutionMode, &G::targetHeight), graphicsFields(&G::multisampling),
      graphicsFields(&G::shadows), graphicsFields(&G::shadowMapSize), graphicsFields(&G::cascades),
      graphicsFields(&G::maxShadowDistance), graphicsFields(&G::maxShadowedLights),
      graphicsFields(&G::shadowSamples), graphicsFields(&G::smallShadows), graphicsFields(&G::specular),
      graphicsFields(&G::fog), graphicsFields(&G::bloom), graphicsFields(&G::temporalAntiAliasing),
      graphicsFields(&G::particleAmount), graphicsFields(&G::particleDistance), graphicsFields(&G::sortParticles),
      modelField(&M::levelOfDetail), modelField(&M::pixelError), modelField(&M::finestModelLevel),
      modelField(&M::maxTextureSize), modelField(&M::compressTextures)
    };
  }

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

TEST(GraphicsQualityPresets, MinimalTurnsTheEffectsOff)
{
  const auto minimal = graphics::presetValues(Preset::minimal);
  const auto& values = minimal.graphics;

  EXPECT_EQ(values.resolutionMode, graphics::ResolutionMode::target);
  EXPECT_EQ(values.targetHeight, 720);
  EXPECT_EQ(values.multisampling, graphics::Multisampling::off);
  EXPECT_EQ(values.shadows, graphics::Shadows::off);
  EXPECT_EQ(values.shadowMapSize, 512);
  EXPECT_EQ(values.cascades, 1);
  EXPECT_FLOAT_EQ(values.maxShadowDistance, 10.0f);
  EXPECT_EQ(values.maxShadowedLights, 0);
  EXPECT_EQ(values.shadowSamples, 1);
  EXPECT_FALSE(values.smallShadows);
  EXPECT_FALSE(values.specular);
  EXPECT_EQ(values.fog, graphics::Fog::off);
  EXPECT_FALSE(values.bloom);
  EXPECT_FALSE(values.temporalAntiAliasing);
  EXPECT_EQ(values.particleAmount, 0);
  EXPECT_FALSE(values.sortParticles);
  EXPECT_EQ(minimal.models, (RenderQuality { .pixelError = 4.0f, .finestModelLevel = 1, .maxTextureSize = 1024 }));
}

TEST(GraphicsQualityPresets, OnlyMinimalDisallowsTemporalAntiAliasing)
{
  for (const auto preset : { Preset::low, Preset::medium, Preset::high })
  {
    EXPECT_TRUE(graphics::presetValues(preset).graphics.temporalAntiAliasing);
  }
}

TEST(GraphicsQualityPresets, LowCapsEverythingItNames)
{
  const auto low = graphics::presetValues(Preset::low).graphics;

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
  const auto medium = graphics::presetValues(Preset::medium).graphics;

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

TEST(GraphicsQualityPresets, SetTheModelAndTextureDetail)
{
  const auto low = graphics::presetValues(Preset::low).models;
  EXPECT_FLOAT_EQ(low.pixelError, 2.0f);
  EXPECT_EQ(low.maxTextureSize, 1024);

  const auto medium = graphics::presetValues(Preset::medium).models;
  EXPECT_FLOAT_EQ(medium.pixelError, 1.0f);
  EXPECT_EQ(medium.maxTextureSize, 2048);

  EXPECT_EQ(graphics::presetValues(Preset::high).models, RenderQuality {});

  for (const auto preset : { Preset::low, Preset::medium, Preset::high })
  {
    const auto models = graphics::presetValues(preset).models;
    EXPECT_TRUE(models.levelOfDetail);
    EXPECT_TRUE(models.compressTextures);
    EXPECT_EQ(models.finestModelLevel, 0);
  }
}

TEST(GraphicsQualityPresets, AreRecognizedIgnoringTheUnreadResolution)
{
  for (const auto preset : presets)
  {
    EXPECT_EQ(graphics::presetOf(graphics::presetValues(preset)), preset);
  }

  auto high = graphics::presetValues(Preset::high).graphics;
  high.targetHeight = 720;
  EXPECT_EQ(presetOfGraphics(high), Preset::high);

  auto low = graphics::presetValues(Preset::low);
  low.graphics.renderScale = 60;
  EXPECT_EQ(graphics::presetOf(low), Preset::low);

  EXPECT_EQ(graphics::presetOf(unlikeAnyPreset), Preset::custom);
  EXPECT_EQ(graphics::presetValues(Preset::custom), Quality {});
}

TEST(GraphicsQualityPresets, AnyOneFieldChangedIsCustomAndChangedBackIsThePresetAgain)
{
  const auto changes = fieldChanges();
  const auto restores = fieldRestores();
  ASSERT_EQ(changes.size(), coveredFields);
  ASSERT_EQ(restores.size(), coveredFields);

  for (const auto preset : presets)
  {
    for (std::size_t field = 0; field < changes.size(); ++field)
    {
      SCOPED_TRACE("preset " + std::to_string(static_cast<int>(preset)) + ", field " + std::to_string(field));

      auto values = graphics::presetValues(preset);
      changes[field](values);
      EXPECT_NE(values, graphics::presetValues(preset));
      EXPECT_EQ(graphics::presetOf(values), Preset::custom);

      restores[field](values, graphics::presetValues(preset));
      EXPECT_EQ(graphics::presetOf(values), preset);
    }
  }
}

TEST(GraphicsQualityPresets, ADeviceThatCannotCompressTexturesStillShowsThePreset)
{
  for (const auto preset : presets)
  {
    auto values = graphics::presetValues(preset);
    values.models.compressTextures = false;

    EXPECT_EQ(graphics::presetOf(values), Preset::custom);
    EXPECT_EQ(graphics::presetOf(values, false), preset);

    values.models.maxTextureSize = 4096;
    EXPECT_EQ(graphics::presetOf(values, false), Preset::custom);
  }
}

TEST_F(GraphicsQualitySettings, ChoosingAPresetWritesEveryCoveredValueAndNoOtherKey)
{
  for (const auto preset : presets)
  {
    SettingsStore settings(m_file);
    graphics::save(settings, unlikeAnyPreset);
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
