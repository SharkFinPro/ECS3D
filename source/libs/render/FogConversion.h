#ifndef FOGCONVERSION_H
#define FOGCONVERSION_H

#include <objects/components/Environment.h>
#include <objects/components/FogSettings.h>
#include "RenderLimits.h"
#include <VulkanEngine/components/renderingManager/PostProcess.h>

// The component's limits must stay inside what the engine accepts: View::setPostProcessSettings throws otherwise.
static_assert(Environment::minFogColor >= 0.0f && Environment::maxFogColor <= 1.0f);
static_assert(Environment::minFogDensity >= 0.0f && Environment::maxFogDensity <= vke::s_maxFogDensity);
static_assert(Environment::minFogHeightFalloff >= 0.0f &&
              Environment::maxFogHeightFalloff <= vke::s_maxFogHeightFalloff);
static_assert(Environment::minFogBaseHeight >= -vke::s_maxFogBaseHeight &&
              Environment::maxFogBaseHeight <= vke::s_maxFogBaseHeight);
static_assert(Environment::minFogAnisotropy > -vke::s_maxFogAnisotropy &&
              Environment::maxFogAnisotropy < vke::s_maxFogAnisotropy);
static_assert(Environment::minFogDistance > 0.0f && Environment::maxFogDistance <= vke::s_maxFogDistance);
static_assert(Environment::minFogAmbient >= 0.0f && Environment::maxFogAmbient <= vke::s_maxFogAmbientIntensity);

[[nodiscard]] inline vke::FogSettings toRendererFog(const FogSettings& fog)
{
  vke::FogSettings settings;

  settings.enabled = fog.density > 0.0f;
  settings.density = fog.density;
  settings.heightFalloff = fog.heightFalloff;
  settings.baseHeight = fog.baseHeight;
  settings.albedo = { fog.color.x, fog.color.y, fog.color.z };
  settings.anisotropy = fog.anisotropy;
  settings.maxDistance = fog.maxDistance;
  settings.ambientIntensity = fog.ambientIntensity;

  return settings;
}

// The fog a view draws: the renderer's default, which is off, without an environment or where fog is not allowed.
[[nodiscard]] inline vke::FogSettings viewFog(const Environment* environment, const RenderLimits& limits)
{
  auto settings = environment && limits.fog ? toRendererFog(environment->getFog()) : vke::FogSettings{};
  settings.detail = limits.lowDetailFog ? vke::FogDetail::low : vke::FogDetail::full;

  return settings;
}

#endif //FOGCONVERSION_H
