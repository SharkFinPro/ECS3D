#include <gtest/gtest.h>

#include "GraphicsQualitySettings.h"

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace {
  namespace graphics = graphicsQualitySettings;
  using graphics::GraphicsQuality;
  using graphics::Preset;
  using graphics::Quality;
  using renderQualitySettings::RenderQuality;

  constexpr std::array presets { Preset::minimal, Preset::low, Preset::medium, Preset::high };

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
