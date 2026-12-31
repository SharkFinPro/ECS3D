#ifndef RENDERLIMITS_H
#define RENDERLIMITS_H

#include <objects/components/LightRenderer.h>
#include <algorithm>
#include <cmath>

// Which lights may cast shadows, whatever the scene asks.
enum class ShadowCasters { none, directional, all };

// What RenderSystem caps in a scene without changing it, since this library does not depend on ECS3DSettings.
// The defaults cap nothing.
struct RenderLimits {
  ShadowCasters shadows = ShadowCasters::all;
  float maxShadowDistance = 0.0f;  // 0 is the scene's own
  bool fog = true;
  bool lowDetailFog = false;
  float particleAmount = 1.0f;     // share of each effect's particles, 0 to 1
  float particleDistance = 0.0f;   // from the camera; 0 is no limit

  bool operator==(const RenderLimits&) const = default;
};

[[nodiscard]] inline bool limitedCastsShadows(const RenderLimits& limits, const LightType type, const bool castsShadows)
{
  const bool allowed = limits.shadows == ShadowCasters::all ||
                       (limits.shadows == ShadowCasters::directional && type == LightType::directional);

  return castsShadows && allowed;
}

[[nodiscard]] inline float limitedShadowDistance(const RenderLimits& limits, const float sceneDistance)
{
  return limits.maxShadowDistance > 0.0f ? std::min(sceneDistance, limits.maxShadowDistance) : sceneDistance;
}

[[nodiscard]] inline float limitedParticleAmount(const float amount)
{
  return std::isnan(amount) ? 1.0f : std::clamp(amount, 0.0f, 1.0f);
}

#endif //RENDERLIMITS_H
