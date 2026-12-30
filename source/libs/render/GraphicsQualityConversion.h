#ifndef GRAPHICSQUALITYCONVERSION_H
#define GRAPHICSQUALITYCONVERSION_H

#include "RenderLimits.h"
#include <GraphicsQualitySettings.h>
#include <VulkanEngine/EngineConfig.h>
#include <VulkanEngine/components/renderingManager/RenderResolution.h>
#include <algorithm>
#include <cstdint>

// What the user's graphics quality preferences mean to the renderer and to RenderSystem. Included by the apps and
// the editor library only, since ECS3DRender does not depend on ECS3DSettings.

[[nodiscard]] inline vke::Multisampling toMultisampling(const graphicsQualitySettings::GraphicsQuality& values)
{
  using Choice = graphicsQualitySettings::Multisampling;

  switch (graphicsQualitySettings::clamp(values).multisampling)
  {
    case Choice::off: return vke::Multisampling::off;
    case Choice::x2: return vke::Multisampling::x2;
    case Choice::x4: return vke::Multisampling::x4;
    case Choice::x8: return vke::Multisampling::x8;
    case Choice::automatic: break;
  }

  return vke::Multisampling::automatic;
}

[[nodiscard]] inline vke::RenderResolution toRenderResolution(const graphicsQualitySettings::GraphicsQuality& values)
{
  const auto clamped = graphicsQualitySettings::clamp(values);

  if (clamped.resolutionMode == graphicsQualitySettings::ResolutionMode::target)
  {
    return { .targetHeight = static_cast<uint32_t>(clamped.targetHeight) };
  }

  return { .scale = static_cast<float>(clamped.renderScale) / 100.0f };
}

// Point and spot maps stop at the renderer's own default size; the choice goes past it for directional maps only.
[[nodiscard]] inline vke::ShadowQuality toShadowQuality(const graphicsQualitySettings::GraphicsQuality& values)
{
  const auto clamped = graphicsQualitySettings::clamp(values);
  const auto size = static_cast<uint32_t>(clamped.shadowMapSize);
  const uint32_t localSize = std::min(size, vke::ShadowQuality{}.pointMapSize);

  return {
    .pointMapSize = localSize,
    .spotMapSize = localSize,
    .directionalMapSize = size,
    .maxCascades = static_cast<uint32_t>(clamped.cascades),
    .filterSamples = static_cast<uint32_t>(clamped.shadowSamples),
    .minCasterTexels = clamped.smallShadows ? 0.0f : 4.0f
  };
}

// A limit of 0 frees every map of that kind.
[[nodiscard]] inline vke::ShadowMapLimits toShadowMapLimits(const graphicsQualitySettings::GraphicsQuality& values)
{
  using graphicsQualitySettings::Shadows;

  const auto clamped = graphicsQualitySettings::clamp(values);
  const auto local = clamped.shadows == Shadows::all ? static_cast<uint32_t>(clamped.maxShadowedLights) : 0u;

  return {
    .pointLights = local,
    .spotLights = local,
    .directionalLights = clamped.shadows == Shadows::off ? 0u : vke::ShadowMapLimits{}.directionalLights
  };
}

// Whether a view of the scene draws the directional lights' cascades.
[[nodiscard]] inline bool drawsDirectionalShadows(const graphicsQualitySettings::GraphicsQuality& values)
{
  return graphicsQualitySettings::clamp(values).shadows != graphicsQualitySettings::Shadows::off;
}

[[nodiscard]] inline vke::LightingDetail toLightingDetail(const graphicsQualitySettings::GraphicsQuality& values)
{
  return values.specular ? vke::LightingDetail::full : vke::LightingDetail::noSpecular;
}

[[nodiscard]] inline RenderLimits toRenderLimits(const graphicsQualitySettings::GraphicsQuality& values)
{
  using graphicsQualitySettings::Fog;
  using graphicsQualitySettings::Shadows;

  const auto clamped = graphicsQualitySettings::clamp(values);
  RenderLimits limits;

  if (clamped.shadows != Shadows::all)
  {
    limits.shadows = clamped.shadows == Shadows::off ? ShadowCasters::none : ShadowCasters::directional;
  }

  limits.maxShadowDistance = clamped.maxShadowDistance;
  limits.fog = clamped.fog != Fog::off;
  limits.lowDetailFog = clamped.fog == Fog::low;
  limits.particleAmount = static_cast<float>(clamped.particleAmount) / 100.0f;
  limits.particleDistance = clamped.particleDistance;

  return limits;
}

// The engine settings among them, for the config an app creates its engine with. The rest is per view or
// RenderSystem's.
inline void setGraphicsQuality(vke::EngineConfig::Rendering& rendering,
                               const graphicsQualitySettings::GraphicsQuality& values)
{
  rendering.multisampling = toMultisampling(values);
  rendering.sortParticles = values.sortParticles;
  rendering.shadowMapLimits = toShadowMapLimits(values);
  rendering.shadowQuality = toShadowQuality(values);
  rendering.lightingDetail = toLightingDetail(values);
}

#endif  // GRAPHICSQUALITYCONVERSION_H
