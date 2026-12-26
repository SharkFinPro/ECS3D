#ifndef RENDERINGTYPECONVERSION_H
#define RENDERINGTYPECONVERSION_H

#include <RenderingSettings.h>
#include <VulkanEngine/components/renderingManager/ViewRules.h>

// Included only by the apps: ECS3DRender itself does not depend on ECS3DSettings.
// Ray tracing is an engine-wide switch; a view keeps deferred shading underneath it.
[[nodiscard]] constexpr vke::ViewShading toViewShading(const renderingSettings::RenderingType type)
{
  return type == renderingSettings::RenderingType::forward ? vke::ViewShading::forward
                                                           : vke::ViewShading::deferred;
}

[[nodiscard]] constexpr bool usesRayTracing(const renderingSettings::RenderingType type)
{
  return type == renderingSettings::RenderingType::rayTraced;
}

#endif  // RENDERINGTYPECONVERSION_H
