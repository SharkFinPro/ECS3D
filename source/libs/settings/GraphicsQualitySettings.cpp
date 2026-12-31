#include "GraphicsQualitySettings.h"
#include "SettingsStore.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <sstream>

namespace graphicsQualitySettings {
  namespace {
    // Stored names, in the order of each enum's values.
    constexpr std::array<const char*, 2> resolutionModeNames { "scale", "target" };
    constexpr std::array<const char*, 5> multisamplingNames { "automatic", "off", "x2", "x4", "x8" };
    constexpr std::array<const char*, 3> shadowsNames { "off", "directional", "all" };
    constexpr std::array<const char*, 3> fogNames { "off", "low", "full" };
    constexpr std::array<const char*, 5> presetNames { "minimal", "low", "medium", "high", "custom" };

    template<typename Choice, std::size_t count>
    [[nodiscard]] Choice supportedChoice(const Choice value, const std::array<const char*, count>&,
                                         const Choice fallback)
    {
      return static_cast<std::size_t>(value) < count ? value : fallback;
    }

    template<typename Choice, std::size_t count>
    [[nodiscard]] Choice readChoice(const SettingsStore& settings, const char* key,
                                    const std::array<const char*, count>& names, const Choice fallback)
    {
      const auto name = settings.get<std::string>(key, "");
      const auto found = std::ranges::find_if(names, [&name](const char* candidate) { return name == candidate; });

      return found != names.end() ? static_cast<Choice>(found - names.begin()) : fallback;
    }

    template<typename Choice, std::size_t count>
    void writeChoice(SettingsStore& settings, const char* key, const std::array<const char*, count>& names,
                     const Choice value)
    {
      settings.set(key, std::string(names[static_cast<std::size_t>(value)]));
    }

    [[nodiscard]] int supportedNumber(const std::span<const int> supported, const double value, const int fallback)
    {
      const auto found = std::ranges::find_if(supported, [value](const int candidate) {
        return static_cast<double>(candidate) == value;
      });

      return found != supported.end() ? *found : fallback;
    }

    // Takes a double so a huge hand-written number is clamped rather than converted out of range.
    [[nodiscard]] int numberInRange(const double value, const int low, const int high, const int fallback)
    {
      return std::isnan(value)
        ? fallback
        : static_cast<int>(std::clamp(value, static_cast<double>(low), static_cast<double>(high)));
    }

    [[nodiscard]] float limitDistance(const double value)
    {
      if (std::isnan(value) || value <= 0.0)
      {
        return 0.0f;
      }

      return static_cast<float>(std::clamp(value, static_cast<double>(minDistance), static_cast<double>(maxDistance)));
    }

    [[nodiscard]] int readSupported(const SettingsStore& settings, const char* key,
                                    const std::span<const int> supported, const int fallback)
    {
      return supportedNumber(supported, settings.get<double>(key, fallback), fallback);
    }

    [[nodiscard]] int readInRange(const SettingsStore& settings, const char* key, const int low, const int high,
                                  const int fallback)
    {
      return numberInRange(settings.get<double>(key, fallback), low, high, fallback);
    }

    void loadImage(const SettingsStore& settings, GraphicsQuality& values)
    {
      values.resolutionMode = readChoice(settings, resolutionModeKey, resolutionModeNames, values.resolutionMode);
      values.renderScale = readInRange(settings, renderScaleKey, minRenderScale, maxRenderScale, values.renderScale);
      values.targetHeight = readSupported(settings, targetHeightKey, targetHeights, values.targetHeight);
      values.multisampling = readChoice(settings, multisamplingKey, multisamplingNames, values.multisampling);
      values.specular = settings.get<bool>(specularKey, values.specular);
      values.fog = readChoice(settings, fogKey, fogNames, values.fog);
      values.bloom = settings.get<bool>(bloomKey, values.bloom);
      values.temporalAntiAliasing = settings.get<bool>(temporalAntiAliasingKey, values.temporalAntiAliasing);
    }

    void loadShadows(const SettingsStore& settings, GraphicsQuality& values)
    {
      values.shadows = readChoice(settings, shadowsKey, shadowsNames, values.shadows);
      values.shadowMapSize = readSupported(settings, shadowMapSizeKey, shadowMapSizes, values.shadowMapSize);
      values.cascades = readInRange(settings, cascadesKey, minCascades, maxCascades, values.cascades);
      values.maxShadowDistance = limitDistance(settings.get<double>(maxShadowDistanceKey, values.maxShadowDistance));
      values.maxShadowedLights = readInRange(settings, maxShadowedLightsKey, 0, maxShadowedLightCount,
                                             values.maxShadowedLights);
      values.shadowSamples = readSupported(settings, shadowSamplesKey, shadowSampleCounts, values.shadowSamples);
      values.smallShadows = settings.get<bool>(smallShadowsKey, values.smallShadows);
    }

    void loadParticles(const SettingsStore& settings, GraphicsQuality& values)
    {
      values.particleAmount = readSupported(settings, particleAmountKey, particleAmounts, values.particleAmount);
      values.particleDistance = limitDistance(settings.get<double>(particleDistanceKey, values.particleDistance));
      values.sortParticles = settings.get<bool>(sortParticlesKey, values.sortParticles);
    }

    [[nodiscard]] GraphicsQuality minimalGraphics()
    {
      return {
        .resolutionMode = ResolutionMode::target,
        .targetHeight = 720,
        .multisampling = Multisampling::off,
        .shadows = Shadows::off,
        .shadowMapSize = 512,
        .cascades = 1,
        .maxShadowDistance = minDistance,
        .maxShadowedLights = 0,
        .shadowSamples = 1,
        .smallShadows = false,
        .specular = false,
        .fog = Fog::off,
        .bloom = false,
        .temporalAntiAliasing = false,
        .particleAmount = 0,
        .particleDistance = 100.0f,
        .sortParticles = false
      };
    }

    [[nodiscard]] GraphicsQuality lowGraphics()
    {
      return {
        .resolutionMode = ResolutionMode::target,
        .targetHeight = 720,
        .multisampling = Multisampling::off,
        .shadows = Shadows::directional,
        .shadowMapSize = 1024,
        .cascades = 2,
        .maxShadowDistance = 60.0f,
        .maxShadowedLights = 4,
        .shadowSamples = 1,
        .smallShadows = false,
        .specular = false,
        .fog = Fog::low,
        .bloom = false,
        .particleAmount = 50,
        .particleDistance = 100.0f,
        .sortParticles = false
      };
    }

    [[nodiscard]] GraphicsQuality mediumGraphics()
    {
      return {
        .resolutionMode = ResolutionMode::target,
        .targetHeight = 1080,
        .shadowMapSize = 1024,
        .cascades = 3,
        .maxShadowDistance = 120.0f,
        .maxShadowedLights = 8,
        .shadowSamples = 4,
        .smallShadows = false,
        .fog = Fog::low
      };
    }

    [[nodiscard]] bool sameGraphics(GraphicsQuality values, const GraphicsQuality& preset)
    {
      if (values.resolutionMode == ResolutionMode::scale)
      {
        values.targetHeight = preset.targetHeight;
      }
      else
      {
        values.renderScale = preset.renderScale;
      }

      return values == preset;
    }

    [[nodiscard]] bool sameModels(renderQualitySettings::RenderQuality values,
                                  const renderQualitySettings::RenderQuality& preset, const bool canCompress)
    {
      if (!canCompress)
      {
        values.compressTextures = preset.compressTextures;
      }

      return values == preset;
    }

    [[nodiscard]] const char* onOff(const bool value)
    {
      return value ? "on" : "off";
    }

    void describeDistance(std::ostream& line, const float distance, const char* none)
    {
      if (distance > 0.0f)
      {
        line << distance;
      }
      else
      {
        line << none;
      }
    }

    void describeImage(std::ostream& line, const GraphicsQuality& values)
    {
      if (values.resolutionMode == ResolutionMode::scale)
      {
        line << "render scale " << values.renderScale << '%';
      }
      else
      {
        line << "target height " << values.targetHeight;
      }

      line << ", multisampling " << multisamplingNames[static_cast<std::size_t>(values.multisampling)]
           << ", specular " << onOff(values.specular) << ", fog " << fogNames[static_cast<std::size_t>(values.fog)]
           << ", bloom " << (values.bloom ? "allowed" : "off") << ", temporal anti-aliasing "
           << (values.temporalAntiAliasing ? "allowed" : "off");
    }

    void describeShadows(std::ostream& line, const GraphicsQuality& values)
    {
      line << ", shadows " << shadowsNames[static_cast<std::size_t>(values.shadows)] << " (map "
           << values.shadowMapSize << ", " << values.cascades << " cascades, distance ";
      describeDistance(line, values.maxShadowDistance, "from the scene");
      line << ", " << values.maxShadowedLights << " lights, " << values.shadowSamples << " samples, small "
           << onOff(values.smallShadows) << ')';
    }

    void describeParticles(std::ostream& line, const GraphicsQuality& values)
    {
      line << ", particles " << values.particleAmount << "% (distance ";
      describeDistance(line, values.particleDistance, "no limit");
      line << ", sorting " << onOff(values.sortParticles) << ')';
    }
  }

  Quality presetValues(const Preset preset)
  {
    switch (preset)
    {
      case Preset::minimal:
        return { minimalGraphics(), { .pixelError = 4.0f, .finestModelLevel = 1, .maxTextureSize = 1024 } };
      case Preset::low: return { lowGraphics(), { .pixelError = 2.0f, .maxTextureSize = 1024 } };
      case Preset::medium: return { mediumGraphics(), { .maxTextureSize = 2048 } };
      case Preset::high:
      case Preset::custom: break;
    }

    return {};
  }

  Preset presetOf(const Quality& values, const bool canCompress)
  {
    for (const auto preset : { Preset::minimal, Preset::low, Preset::medium, Preset::high })
    {
      const Quality candidate = presetValues(preset);

      if (sameGraphics(values.graphics, candidate.graphics) &&
          sameModels(values.models, candidate.models, canCompress))
      {
        return preset;
      }
    }

    return Preset::custom;
  }

  int snapRenderScale(const int percent)
  {
    const int inRange = std::clamp(percent, minRenderScale, maxRenderScale);

    return (inRange + renderScaleStep / 2) / renderScaleStep * renderScaleStep;
  }

  GraphicsQuality clamp(GraphicsQuality values)
  {
    const GraphicsQuality defaults;

    values.resolutionMode = supportedChoice(values.resolutionMode, resolutionModeNames, defaults.resolutionMode);
    values.renderScale = std::clamp(values.renderScale, minRenderScale, maxRenderScale);
    values.targetHeight = supportedNumber(targetHeights, values.targetHeight, defaults.targetHeight);
    values.multisampling = supportedChoice(values.multisampling, multisamplingNames, defaults.multisampling);
    values.shadows = supportedChoice(values.shadows, shadowsNames, defaults.shadows);
    values.shadowMapSize = supportedNumber(shadowMapSizes, values.shadowMapSize, defaults.shadowMapSize);
    values.cascades = std::clamp(values.cascades, minCascades, maxCascades);
    values.maxShadowDistance = limitDistance(values.maxShadowDistance);
    values.maxShadowedLights = std::clamp(values.maxShadowedLights, 0, maxShadowedLightCount);
    values.shadowSamples = supportedNumber(shadowSampleCounts, values.shadowSamples, defaults.shadowSamples);
    values.fog = supportedChoice(values.fog, fogNames, defaults.fog);
    values.particleAmount = supportedNumber(particleAmounts, values.particleAmount, defaults.particleAmount);
    values.particleDistance = limitDistance(values.particleDistance);

    return values;
  }

  GraphicsQuality load(const SettingsStore& settings)
  {
    GraphicsQuality values;

    loadImage(settings, values);
    loadShadows(settings, values);
    loadParticles(settings, values);

    return values;
  }

  void save(SettingsStore& settings, const GraphicsQuality& values)
  {
    const GraphicsQuality clamped = clamp(values);

    writeChoice(settings, resolutionModeKey, resolutionModeNames, clamped.resolutionMode);
    settings.set(renderScaleKey, clamped.renderScale);
    settings.set(targetHeightKey, clamped.targetHeight);
    writeChoice(settings, multisamplingKey, multisamplingNames, clamped.multisampling);
    writeChoice(settings, shadowsKey, shadowsNames, clamped.shadows);
    settings.set(shadowMapSizeKey, clamped.shadowMapSize);
    settings.set(cascadesKey, clamped.cascades);
    settings.set(maxShadowDistanceKey, clamped.maxShadowDistance);
    settings.set(maxShadowedLightsKey, clamped.maxShadowedLights);
    settings.set(shadowSamplesKey, clamped.shadowSamples);
    settings.set(smallShadowsKey, clamped.smallShadows);
    settings.set(specularKey, clamped.specular);
    writeChoice(settings, fogKey, fogNames, clamped.fog);
    settings.set(bloomKey, clamped.bloom);
    settings.set(temporalAntiAliasingKey, clamped.temporalAntiAliasing);
    settings.set(particleAmountKey, clamped.particleAmount);
    settings.set(particleDistanceKey, clamped.particleDistance);
    settings.set(sortParticlesKey, clamped.sortParticles);
  }

  Quality loadQuality(const SettingsStore& settings)
  {
    return { load(settings), renderQualitySettings::load(settings) };
  }

  void save(SettingsStore& settings, const Quality& values)
  {
    save(settings, values.graphics);
    renderQualitySettings::save(settings, values.models);
  }

  postProcessingSettings::PostProcessing limitPostProcessing(postProcessingSettings::PostProcessing values,
                                                             const GraphicsQuality& quality)
  {
    values.bloom = values.bloom && quality.bloom;
    values.taa = values.taa && quality.temporalAntiAliasing;

    return values;
  }

  std::string describe(const Quality& values, const bool canCompress)
  {
    const GraphicsQuality clamped = clamp(values.graphics);
    const Preset preset = presetOf({ clamped, renderQualitySettings::clamp(values.models) }, canCompress);
    std::ostringstream line;

    line << "graphics " << presetNames[static_cast<std::size_t>(preset)] << ": ";
    describeImage(line, clamped);
    describeShadows(line, clamped);
    describeParticles(line, clamped);

    return line.str();
  }
}
