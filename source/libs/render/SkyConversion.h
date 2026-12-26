#ifndef SKYCONVERSION_H
#define SKYCONVERSION_H

#include <objects/components/Environment.h>
#include <objects/components/SkySettings.h>
#include <VulkanEngine/components/renderingManager/Sky.h>

// The component's limits must stay inside what the engine accepts: View::setSkySettings throws otherwise.
static_assert(Environment::minColor >= 0.0f && Environment::maxColor <= vke::s_maxSkyColor);
static_assert(Environment::minHorizonFalloff >= vke::s_minSkyHorizonFalloff &&
              Environment::maxHorizonFalloff <= vke::s_maxSkyHorizonFalloff);
static_assert(Environment::minDiscRadius >= 0.0f && Environment::maxDiscRadius <= vke::s_maxSkyDiscRadius);
static_assert(Environment::minDiscGlow >= 0.0f && Environment::maxDiscGlow <= vke::s_maxSkyGlowIntensity);
static_assert(Environment::minDiscGlowFalloff >= 1.0f &&
              Environment::maxDiscGlowFalloff <= vke::s_maxSkyGlowFalloff);
static_assert(Environment::minStarIntensity >= 0.0f && Environment::maxStarIntensity <= vke::s_maxSkyColor);
static_assert(Environment::minStarDensity >= 0.0f && Environment::maxStarDensity <= 1.0f);

[[nodiscard]] inline vke::SkySettings toRendererSky(const SkySettings& sky)
{
  vke::SkySettings settings;

  settings.zenithColor = sky.zenithColor;
  settings.horizonColor = sky.horizonColor;
  settings.groundColor = sky.groundColor;
  settings.horizonFalloff = sky.horizonFalloff;

  settings.disc.enabled = sky.discRadius > 0.0f;
  settings.disc.direction = sky.discDirection;
  settings.disc.color = sky.discColor;
  settings.disc.glowIntensity = sky.discGlow;
  settings.disc.glowFalloff = sky.discGlowFalloff;

  // The engine refuses a zero radius even for a disc that is off, so its default stays.
  if (settings.disc.enabled)
  {
    settings.disc.angularRadiusDegrees = sky.discRadius;
  }

  settings.stars.enabled = sky.starIntensity > 0.0f;
  settings.stars.density = sky.starDensity;

  if (settings.stars.enabled)
  {
    settings.stars.intensity = sky.starIntensity;
  }

  return settings;
}

#endif //SKYCONVERSION_H
