#ifndef RENDERQUALITYCONVERSION_H
#define RENDERQUALITYCONVERSION_H

#include <RenderQualitySettings.h>
#include <VulkanEngine/components/assets/textures/TextureCompression.h>
#include <VulkanEngine/components/renderingManager/LevelOfDetail.h>
#include <cstdint>

// Included by the apps and the editor library: ECS3DRender itself does not depend on ECS3DSettings.
[[nodiscard]] inline vke::LevelOfDetail toLevelOfDetail(const renderQualitySettings::RenderQuality& values)
{
  const auto clamped = renderQualitySettings::clamp(values);

  return { .pixelError = clamped.levelOfDetail ? clamped.pixelError : 0.0f };
}

[[nodiscard]] inline uint32_t toFinestModelLod(const renderQualitySettings::RenderQuality& values)
{
  const auto clamped = renderQualitySettings::clamp(values);

  return clamped.levelOfDetail ? static_cast<uint32_t>(clamped.finestModelLevel) : 0u;
}

[[nodiscard]] inline uint32_t toMaxTextureDimension(const renderQualitySettings::RenderQuality& values)
{
  return static_cast<uint32_t>(renderQualitySettings::clamp(values).maxTextureSize);
}

[[nodiscard]] inline vke::TextureCompression toTextureCompression(const renderQualitySettings::RenderQuality& values)
{
  return values.compressTextures ? vke::TextureCompression::fast : vke::TextureCompression::none;
}

[[nodiscard]] inline renderQualitySettings::RenderQuality withActiveCompression(
  renderQualitySettings::RenderQuality values, const vke::TextureCompression active)
{
  values.compressTextures = active != vke::TextureCompression::none;

  return values;
}

#endif  // RENDERQUALITYCONVERSION_H
