#ifndef SKYSETTINGS_H
#define SKYSETTINGS_H

#include <glm/vec3.hpp>
#include <type_traits>

// Crosses to C# by pointer, so the member order is the ABI.
struct SkySettings {
  glm::vec3 zenithColor = glm::vec3(30.0f, 125.0f, 200.0f) / 255.0f;
  glm::vec3 horizonColor = glm::vec3(230.0f, 242.0f, 255.0f) / 255.0f;
  glm::vec3 groundColor = glm::vec3(30.0f, 125.0f, 200.0f) / 255.0f;
  float horizonFalloff = 6.0f;
  // From the eye toward the disc.
  glm::vec3 discDirection{0.0f, 1.0f, 0.0f};
  glm::vec3 discColor{1.0f, 1.0f, 1.0f};
  // Degrees; 0 is no disc.
  float discRadius = 0.0f;
  float discGlow = 0.0f;
  float discGlowFalloff = 200.0f;
  // 0 is no stars.
  float starIntensity = 0.0f;
  float starDensity = 0.05f;

  [[nodiscard]] bool operator==(const SkySettings& other) const = default;
};

static_assert(sizeof(SkySettings) == 21 * sizeof(float));
static_assert(std::is_standard_layout_v<SkySettings>);

#endif //SKYSETTINGS_H
