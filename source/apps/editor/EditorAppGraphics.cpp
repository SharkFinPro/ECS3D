#include "EditorApp.h"
#include <GraphicsQualityConversion.h>
#include <ModelPreview.h>
#include <RenderSystem.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/lighting/LightingManager.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <tuple>

namespace
{
  // Each setter is called only for a new value: some build GPU objects again.
  void applyShadows(vke::LightingManager& lighting, const graphicsQualitySettings::GraphicsQuality& values)
  {
    const auto limits = toShadowMapLimits(values);
    const auto limitsNow = lighting.getShadowMapLimits();
    if (std::tie(limits.pointLights, limits.spotLights, limits.directionalLights) !=
        std::tie(limitsNow.pointLights, limitsNow.spotLights, limitsNow.directionalLights))
    {
      lighting.setShadowMapLimits(limits);
    }

    const auto quality = toShadowQuality(values);
    const auto now = lighting.getShadowQuality();
    if (std::tie(quality.pointMapSize, quality.spotMapSize, quality.directionalMapSize, quality.maxCascades,
                 quality.filterSamples, quality.minCasterTexels) !=
        std::tie(now.pointMapSize, now.spotMapSize, now.directionalMapSize, now.maxCascades, now.filterSamples,
                 now.minCasterTexels))
    {
      lighting.setShadowQuality(quality);
    }
  }

  void applyEngineQuality(const vke::VulkanEngine& renderer, const graphicsQualitySettings::GraphicsQuality& values)
  {
    const auto rendering = renderer.getRenderingManager();
    if (const auto multisampling = toMultisampling(values); multisampling != rendering->getMultisampling())
    {
      rendering->setMultisampling(multisampling);
    }

    if (values.sortParticles != rendering->isParticleSortingEnabled())
    {
      rendering->setParticleSorting(values.sortParticles);
    }

    const auto lighting = renderer.getLightingManager();
    if (const auto detail = toLightingDetail(values); detail != lighting->getLightingDetail())
    {
      lighting->setLightingDetail(detail);
    }

    applyShadows(*lighting, values);
  }

  void applyResolution(vke::View& view, const graphicsQualitySettings::GraphicsQuality& values)
  {
    if (const auto resolution = toRenderResolution(values); resolution != view.getRenderResolution())
    {
      view.setRenderResolution(resolution);
    }
  }
}

void EditorApp::applyGraphicsQuality(const graphicsQualitySettings::GraphicsQuality& quality) const
{
  applyEngineQuality(*m_renderer, quality);

  applyResolution(*m_sceneView, quality);
  if (const bool shadows = drawsDirectionalShadows(quality); shadows != m_sceneView->getDirectionalShadows())
  {
    m_sceneView->setDirectionalShadows(shadows);
  }

  // The previews show one thing alone, so they never draw the scene's cascades.
  for (const auto& view : { m_particlePanelView.view(), m_modelPreview->preview().view() })
  {
    if (view)
    {
      applyResolution(*view, quality);
    }
  }

  m_renderSystem->setLimits(toRenderLimits(quality));
}
