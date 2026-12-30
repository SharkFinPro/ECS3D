#ifndef GRAPHICSQUALITYSETTINGS_H
#define GRAPHICSQUALITYSETTINGS_H

#include "PostProcessingSettings.h"
#include <array>
#include <string>

class SettingsStore;

// Per-user preferences that cap what a scene asks the renderer for, without changing the scene. One choice covers
// the editor and the client, both read from the editor's settings file. The defaults cap nothing.
namespace graphicsQualitySettings {
  enum class ResolutionMode { scale, target };
  enum class Multisampling { automatic, off, x2, x4, x8 };
  enum class Shadows { off, directional, all };
  enum class Fog { off, low, full };
  enum class Preset { low, medium, high, custom };

  inline constexpr int minRenderScale = 50;
  inline constexpr int maxRenderScale = 100;
  inline constexpr std::array<int, 4> targetHeights { 720, 900, 1080, 1440 };
  inline constexpr std::array<int, 3> shadowMapSizes { 512, 1024, 2048 };
  inline constexpr int minCascades = 1;
  inline constexpr int maxCascades = 4;
  inline constexpr int maxShadowedLightCount = 16;
  inline constexpr std::array<int, 3> shadowSampleCounts { 1, 4, 16 };
  inline constexpr std::array<int, 4> particleAmounts { 0, 25, 50, 100 };
  // Of both distances, apart from 0.
  inline constexpr float minDistance = 10.0f;
  inline constexpr float maxDistance = 1000.0f;

  inline constexpr const char* resolutionModeKey = "display.resolutionMode";
  inline constexpr const char* renderScaleKey = "display.renderScale";
  inline constexpr const char* targetHeightKey = "display.targetHeight";
  inline constexpr const char* multisamplingKey = "display.multisampling";
  inline constexpr const char* shadowsKey = "display.shadows";
  inline constexpr const char* shadowMapSizeKey = "display.shadowMapSize";
  inline constexpr const char* cascadesKey = "display.shadowCascades";
  inline constexpr const char* maxShadowDistanceKey = "display.maxShadowDistance";
  inline constexpr const char* maxShadowedLightsKey = "display.maxShadowedLights";
  inline constexpr const char* shadowSamplesKey = "display.shadowSamples";
  inline constexpr const char* smallShadowsKey = "display.smallShadows";
  inline constexpr const char* specularKey = "display.specular";
  inline constexpr const char* fogKey = "display.fog";
  inline constexpr const char* bloomKey = "display.bloom";
  inline constexpr const char* particleAmountKey = "display.particleAmount";
  inline constexpr const char* particleDistanceKey = "display.particleDistance";
  inline constexpr const char* sortParticlesKey = "display.sortParticles";

  struct GraphicsQuality {
    ResolutionMode resolutionMode = ResolutionMode::scale;
    int renderScale = 100;       // percent, read in scale mode
    int targetHeight = 1080;     // read in target mode
    Multisampling multisampling = Multisampling::automatic;
    Shadows shadows = Shadows::all;
    int shadowMapSize = 2048;
    int cascades = 4;
    float maxShadowDistance = 0.0f;  // 0 is the scene's own
    int maxShadowedLights = 16;      // point lights and spot lights each
    int shadowSamples = 16;
    bool smallShadows = true;
    bool specular = true;
    Fog fog = Fog::full;
    bool bloom = true;               // allowed, not turned on
    int particleAmount = 100;        // percent
    float particleDistance = 0.0f;   // 0 is no limit
    bool sortParticles = true;

    bool operator==(const GraphicsQuality&) const = default;
  };

  // custom gives the defaults.
  [[nodiscard]] GraphicsQuality presetValues(Preset preset);

  // The preset the values amount to, else custom. The resolution field the mode does not read is ignored.
  [[nodiscard]] Preset presetOf(const GraphicsQuality& values);

  // Every number into its range; a NaN or an unsupported choice becomes the default.
  [[nodiscard]] GraphicsQuality clamp(GraphicsQuality values);

  [[nodiscard]] GraphicsQuality load(const SettingsStore& settings);
  void save(SettingsStore& settings, const GraphicsQuality& values);

  // The post effects with bloom turned off where the quality does not allow it. Apply it after the scene's
  // PostProcessing has been blended in, since a scene can turn bloom on.
  [[nodiscard]] postProcessingSettings::PostProcessing limitBloom(postProcessingSettings::PostProcessing values,
                                                                  const GraphicsQuality& quality);

  // One line for the startup log.
  [[nodiscard]] std::string describe(const GraphicsQuality& values);
}

#endif  // GRAPHICSQUALITYSETTINGS_H
