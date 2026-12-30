#ifndef POSTPROCESSINGRANGES_H
#define POSTPROCESSINGRANGES_H

#include <array>
#include <cstdint>

// What the player's post processing preferences and a scene's PostProcessing component share.
namespace postProcessing {
  // The value goes on the wire, so the list is append only.
  enum class ToneMap : std::uint8_t { clamp, reinhard, acesFitted, khronosPbrNeutral };

  // The saved and the shown names, both in ToneMap order.
  inline constexpr std::array<const char*, 4> toneMapNames { "clamp", "reinhard", "acesFitted", "khronosPbrNeutral" };
  inline constexpr std::array<const char*, 4> toneMapLabels {
    "Clamp", "Reinhard", "ACES fitted", "Khronos PBR Neutral"
  };

  inline constexpr float minExposureEv = -10.0f;
  inline constexpr float maxExposureEv = 10.0f;
  inline constexpr float minBloomIntensity = 0.0f;
  inline constexpr float maxBloomIntensity = 1.0f;
  inline constexpr float minBloomThreshold = 0.0f;
  inline constexpr float maxBloomThreshold = 10.0f;
}

#endif //POSTPROCESSINGRANGES_H
