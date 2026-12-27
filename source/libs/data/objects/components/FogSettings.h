#ifndef FOGSETTINGS_H
#define FOGSETTINGS_H

#include <glm/vec3.hpp>
#include <type_traits>

// Crosses to C# by pointer, so the member order is the ABI.
struct FogSettings {
  // The share of light the fog scatters, per channel.
  glm::vec3 color{1.0f, 1.0f, 1.0f};
  // Extinction per world unit at baseHeight and below; 0 is no fog.
  float density = 0.0f;
  // Above baseHeight the density is density * exp(-heightFalloff * (y - baseHeight)).
  float heightFalloff = 0.02f;
  float baseHeight = 0.0f;
  // Positive scatters forward, so the fog glows toward the sun.
  float anisotropy = 0.3f;
  // World units (5 per meter).
  float maxDistance = 1000.0f;
  // Scales the sky's light in the fog; at 1 distant fog is about as bright as the sky.
  float ambientIntensity = 1.0f;

  [[nodiscard]] bool operator==(const FogSettings& other) const = default;
};

static_assert(sizeof(FogSettings) == 9 * sizeof(float));
static_assert(std::is_standard_layout_v<FogSettings>);

#endif //FOGSETTINGS_H
