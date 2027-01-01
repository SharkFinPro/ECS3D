#include "ModelPreview.h"
#include <GpuAssetCache.h>
#include <ModelFraming.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/assets/objects/Model.h>
#include <VulkanEngine/components/assets/objects/RenderObject.h>
#include <VulkanEngine/components/lighting/LightingManager.h>
#include <VulkanEngine/components/lighting/lights/DirectionalLight.h>
#include <VulkanEngine/components/renderingManager/LevelOfDetail.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/renderer3D/Renderer3D.h>
#include <imgui.h>
#include <utility>

namespace {
  constexpr float fieldOfViewDegrees = 45.0f;
  // Zoom limits, as parts of the framed distance.
  constexpr float nearestZoom = 0.3f;
  constexpr float farthestZoom = 6.0f;

  vke::ViewConfig viewConfig()
  {
    constexpr glm::vec3 background(0.16f, 0.17f, 0.19f);

    vke::ViewConfig config;
    config.name = "Model Preview";
    config.presentation = vke::ViewPresentation::application;
    config.rendering = vke::ViewRendering::onRequest;
    config.fieldOfViewDegrees = fieldOfViewDegrees;
    config.nearPlane = 0.01f;
    config.farPlane = 100.0f;
    config.draws2D = false;
    config.directionalShadows = false;
    config.drawsGrid = false;
    // Forward shading keeps multisampled edges.
    config.shading = vke::ViewShading::forward;
    config.sky.zenithColor = background;
    config.sky.horizonColor = background;
    config.sky.groundColor = background;
    return config;
  }

  void frameCamera(OrbitCamera& camera)
  {
    const float framed = modelFraming::framingDistance(fieldOfViewDegrees);

    camera.resetAngles();
    camera.setDistanceLimits(framed * nearestZoom, framed * farthestZoom);
    camera.setDistance(framed);
  }
}

ModelPreview::ModelPreview(std::shared_ptr<GpuAssetCache> assetCache)
  : m_assetCache(std::move(assetCache))
{}

bool ModelPreview::show(const uuids::uuid& model, const float width, const float height)
{
  if (m_failedModel == model || !m_assetCache->getModel(model))
  {
    return false;
  }

  if (!m_preview.isOpen())
  {
    if (!m_preview.open(m_assetCache->getRenderer()->getRenderingManager(), viewConfig()))
    {
      m_failedModel = model;
      return false;
    }

    m_gate.forget();
  }

  if (m_model != model)
  {
    frameModel(model);
  }

  m_preview.view()->drawImage(width, height);
  m_preview.handleImageInput();

  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
  {
    frameCamera(m_preview.camera());
  }

  m_width = width;
  m_height = height;
  m_shown = true;
  return true;
}

void ModelPreview::sync(const std::optional<uuids::uuid>& selectedModel)
{
  // A failed view is tried again with the next selection.
  if (selectedModel != m_failedModel)
  {
    m_failedModel.reset();
  }

  if (selectedModel != m_model)
  {
    releaseObject();
    m_preview.close();
    return;
  }

  // The object of before a reset holds the old mesh, also while the Inspector is hidden.
  if (m_object && m_objectResetCount != m_assetCache->getResetCount())
  {
    releaseObject();
  }

  // A reload can leave a model that no longer loads.
  if (m_preview.isOpen() && !m_assetCache->getModel(m_model))
  {
    releaseObject();
    m_preview.close();
  }
}

void ModelPreview::submit()
{
  if (!std::exchange(m_shown, false) || !m_preview.isOpen())
  {
    return;
  }

  if (!m_object || m_objectResetCount != m_assetCache->getResetCount())
  {
    buildObject();
  }

  if (!m_object)
  {
    return;
  }

  const auto renderer = m_assetCache->getRenderer();

  m_preview.applyCamera();
  submitLight();
  renderer->getRenderingManager()->getRenderer3D()->renderObject(m_object, vke::PipelineType::object, nullptr,
                                                                 m_preview.mask());

  requestFrames();
}

void ModelPreview::submitLight()
{
  auto& lighting = *m_assetCache->getRenderer()->getLightingManager();
  auto& camera = m_preview.camera();
  const glm::vec3 direction = modelFraming::keyLightDirection(camera.position(), camera.target());

  if (!m_light)
  {
    // Moderate, since a scene's own light never adds to it and white should not clip.
    m_light = std::dynamic_pointer_cast<vke::DirectionalLight>(
      lighting.createDirectionalLight(direction, glm::vec3(1.0f), 0.07f, 0.87f, 0.15f));
    m_light->setCastsShadows(false);
  }

  m_light->setDirection(direction);
  lighting.renderLight(m_light, m_preview.mask());
}

void ModelPreview::frameModel(const uuids::uuid& model)
{
  m_model = model;
  releaseObject();
  frameCamera(m_preview.camera());
}

void ModelPreview::buildObject()
{
  releaseObject();

  m_object = m_assetCache->createPreviewObject(m_model);
  m_objectResetCount = m_assetCache->getResetCount();

  if (!m_object)
  {
    return;
  }

  const auto& bounds = m_object->getModel()->getBounds();
  const auto placement = modelFraming::place(bounds.min, bounds.max);
  m_object->setScale(placement.scale);
  m_object->setPosition(placement.position);
}

void ModelPreview::releaseObject()
{
  if (m_object)
  {
    m_assetCache->getRenderer()->getAssetManager()->release(std::move(m_object));
    m_object.reset();
  }
}

void ModelPreview::requestFrames()
{
  const auto renderer = m_assetCache->getRenderer();
  const auto& mesh = m_object->getModel();
  auto& camera = m_preview.camera();

  const auto& levelOfDetail = renderer->getRenderingManager()->getLevelOfDetail();

  const PreviewLook look{
    .model = m_model,
    .mesh = mesh.get(),
    .resetCount = m_objectResetCount,
    .yawDegrees = camera.yawDegrees(),
    .pitchDegrees = camera.pitchDegrees(),
    .distance = camera.distance(),
    .width = m_width,
    .height = m_height,
    .lightingDetail = static_cast<int>(renderer->getLightingManager()->getLightingDetail()),
    .rayTracing = renderer->getRenderingManager()->isRayTracingEnabled(),
    .lodPixelError = levelOfDetail.pixelError,
    .lodFinestLevel = levelOfDetail.finestLevel,
    .meshLodCount = mesh->getLodCount(),
    .meshFinestResidentLevel = mesh->getFinestResidentLevel()
  };

  const bool streaming = mesh->getResidentLevelsStatus() == vke::ResidentLevelsStatus::changing;

  if (const auto frames = m_gate.frames(look, streaming))
  {
    m_preview.view()->requestRender(frames);
  }
}
