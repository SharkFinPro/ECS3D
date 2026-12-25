#ifndef POSTPROCESSINGSETTINGS_H
#define POSTPROCESSINGSETTINGS_H

#include <string>

class SettingsStore;

// Per-user preferences for the renderer's per-view post effects. The defaults leave the scene image unchanged.
namespace postProcessingSettings {
  enum class ToneMap { clamp, reinhard, acesFitted, khronosPbrNeutral };

  inline constexpr float minTaaCurrentWeight = 0.02f;
  inline constexpr float maxTaaCurrentWeight = 0.5f;
  inline constexpr float minExposureEv = -10.0f;
  inline constexpr float maxExposureEv = 10.0f;
  inline constexpr float minBloomIntensity = 0.0f;
  inline constexpr float maxBloomIntensity = 1.0f;
  inline constexpr float minBloomThreshold = 0.0f;
  inline constexpr float maxBloomThreshold = 10.0f;

  struct PostProcessing {
    bool taa = false;
    float taaCurrentWeight = 0.1f;
    ToneMap toneMap = ToneMap::clamp;
    bool autoExposure = false;
    float exposureEv = 0.0f;
    bool bloom = false;
    float bloomIntensity = 0.05f;
    float bloomThreshold = 1.0f;

    bool operator==(const PostProcessing&) const = default;
  };

  struct Keys {
    const char* taa;
    const char* taaCurrentWeight;
    const char* toneMap;
    const char* autoExposure;
    const char* exposureEv;
    const char* bloom;
    const char* bloomIntensity;
    const char* bloomThreshold;
  };

  inline constexpr Keys clientKeys {
    "client.display.taa", "client.display.taaCurrentWeight", "client.display.toneMap",
    "client.display.autoExposure", "client.display.exposureEv", "client.display.bloom",
    "client.display.bloomIntensity", "client.display.bloomThreshold"
  };

  inline constexpr Keys editorKeys {
    "editor.display.taa", "editor.display.taaCurrentWeight", "editor.display.toneMap",
    "editor.display.autoExposure", "editor.display.exposureEv", "editor.display.bloom",
    "editor.display.bloomIntensity", "editor.display.bloomThreshold"
  };

  // Every number into its range; a NaN or an unknown operator becomes the default.
  [[nodiscard]] PostProcessing clamp(PostProcessing values);

  // Clamped, so a hand-edited file cannot hand the renderer a value it throws on.
  [[nodiscard]] PostProcessing read(const SettingsStore& settings, const Keys& keys);
  void write(SettingsStore& settings, const Keys& keys, const PostProcessing& values);

  // One line for the startup log.
  [[nodiscard]] std::string describe(const PostProcessing& values);
}

#endif  // POSTPROCESSINGSETTINGS_H
