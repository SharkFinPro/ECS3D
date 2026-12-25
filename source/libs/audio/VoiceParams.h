#ifndef VOICEPARAMS_H
#define VOICEPARAMS_H

#include <glm/vec3.hpp>

struct VoiceParams {
  float gain = 1.0f;
  float pitch = 1.0f;
  bool looping = false;
  bool spatial = false;
  glm::vec3 position{0.0f};
  float minDistance = 1.0f;
  float maxDistance = 50.0f;
};

namespace audioLimits {
  inline constexpr float maxGain = 8.0f;
  inline constexpr float minPitch = 0.0625f;
  inline constexpr float maxPitch = 16.0f;
  // Keeps squared distances finite in float.
  inline constexpr float maxCoordinate = 1.0e9f;
}

// A non-finite value takes its default (0 for a position component); the rest is clamped: gain to [0, maxGain],
// pitch to [minPitch, maxPitch], coordinates and distances to maxCoordinate, distances to 0 and up, and maxDistance
// to minDistance and up.
[[nodiscard]] VoiceParams sanitizeVoiceParams(const VoiceParams& params);

#endif  // VOICEPARAMS_H
