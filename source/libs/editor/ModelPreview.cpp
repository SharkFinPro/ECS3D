#include "ModelPreview.h"
#include "AssetDisplay.h"
#include "GuiComponents.h"
#include <GpuAssetCache.h>
#include <ModelFraming.h>
#include <RiggedModelKinds.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/assets/objects/Model.h>
#include <VulkanEngine/components/assets/objects/RenderObject.h>
#include <VulkanEngine/components/assets/objects/RiggedModel.h>
#include <VulkanEngine/components/assets/objects/RiggedObject.h>
#include <VulkanEngine/components/window/Window.h>
#include <VulkanEngine/components/lighting/LightingManager.h>
#include <VulkanEngine/components/lighting/lights/DirectionalLight.h>
#include <VulkanEngine/components/renderingManager/LevelOfDetail.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/renderer3D/Renderer3D.h>
#include <imgui.h>
#include <algorithm>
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

  // Both kinds of object are placed by the flattened model's bounds.
  template <typename Object, typename Bounds>
  void placeInView(Object& object, const Bounds& bounds)
  {
    const auto placement = modelFraming::place(bounds.min, bounds.max);
    object.setScale(placement.scale);
    object.setPosition(placement.position);
  }
}

ModelPreview::ModelPreview(std::shared_ptr<GpuAssetCache> assetCache)
  : m_assetCache(std::move(assetCache))
{}

bool ModelPreview::show(const uuids::uuid& model, const float width, const float height,
                        const std::optional<ClipPreview>& clip)
{
  if (m_failedModel == model || !m_assetCache->getModel(model))
  {
    return false;
  }

  if (m_model != model)
  {
    frameModel(model);
  }

  m_clip = clip;
  // The rig comes before the view, so that none is open for a rig that cannot be made.
  if (m_clip && !prepareRig())
  {
    m_preview.close();
    return false;
  }

  if (!openView())
  {
    return false;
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

bool ModelPreview::openView()
{
  if (m_preview.isOpen())
  {
    return true;
  }

  if (!m_preview.open(m_assetCache->getRenderer()->getRenderingManager(), viewConfig()))
  {
    m_failedModel = m_model;
    return false;
  }

  m_gate.forget();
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
    releaseModelObject();
  }

  dropOutdatedRig();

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

  if (!prepareObject())
  {
    return;
  }

  m_preview.applyCamera();
  submitLight();
  submitObject();

  requestFrames();
}

void ModelPreview::submitObject()
{
  auto& renderer3D = *m_assetCache->getRenderer()->getRenderingManager()->getRenderer3D();

  if (!m_rig)
  {
    renderer3D.renderObject(m_object, vke::PipelineType::object, nullptr, m_preview.mask());
    return;
  }

  m_assetCache->poseRig(m_model, *m_rig, *m_playback, { .stopped = true, .shown = std::nullopt, .preview = m_clip },
                        nullptr);
  renderer3D.renderRiggedObject(m_rig, vke::PipelineType::object, nullptr, m_preview.mask());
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

bool ModelPreview::prepareObject()
{
  if (m_clip)
  {
    return prepareRig();
  }

  releaseRig();

  if (!m_object || m_objectResetCount != m_assetCache->getResetCount())
  {
    buildObject();
  }

  return m_object != nullptr;
}

bool ModelPreview::prepareRig()
{
  releaseModelObject();
  dropOutdatedRig();

  if (!m_rig)
  {
    buildRig();
  }

  return m_rig != nullptr;
}

void ModelPreview::buildObject()
{
  releaseObject();

  m_object = m_assetCache->createPreviewObject(m_model);
  m_objectResetCount = m_assetCache->getResetCount();

  if (m_object)
  {
    placeInView(*m_object, m_object->getModel()->getBounds());
  }
}

void ModelPreview::buildRig()
{
  const auto& registry = *m_assetCache->getAssetRegistry();
  const RigAttempt attempt{ m_model, registry.getVersion(), m_assetCache->getResetCount() };
  const auto flattened = m_assetCache->getModel(m_model);

  if (m_failedRig == attempt || !flattened)
  {
    return;
  }

  m_rig = m_assetCache->createPreviewRig(m_model);

  if (!m_rig)
  {
    m_failedRig = attempt;
    return;
  }

  m_rigSkeleton = rigSkeletonRecord(registry, m_model);
  m_rigRegistryVersion = attempt.registryVersion;
  m_objectResetCount = attempt.resetCount;
  m_playback.emplace();
  placeInView(*m_rig, flattened->getBounds());
}

void ModelPreview::dropOutdatedRig()
{
  if (!m_rig)
  {
    return;
  }

  if (m_objectResetCount != m_assetCache->getResetCount())
  {
    releaseRig();
    return;
  }

  const auto& registry = *m_assetCache->getAssetRegistry();
  if (m_rigRegistryVersion == registry.getVersion())
  {
    return;
  }

  m_rigRegistryVersion = registry.getVersion();

  if (rigSkeletonRecord(registry, m_model) != m_rigSkeleton)
  {
    releaseRig();
  }
}

void ModelPreview::releaseObject()
{
  releaseModelObject();
  releaseRig();
}

void ModelPreview::releaseModelObject()
{
  if (m_object)
  {
    m_assetCache->getRenderer()->getAssetManager()->release(std::move(m_object));
    m_object.reset();
  }
}

void ModelPreview::releaseRig()
{
  if (m_rig)
  {
    m_assetCache->getRenderer()->getAssetManager()->release(std::move(m_rig));
    m_rig.reset();
  }

  m_playback.reset();
  m_rigSkeleton.reset();
}

ModelPreview::MeshState ModelPreview::meshState() const
{
  MeshState state;

  const auto add = [&state](const vke::Model& mesh) {
    state.lodCount += mesh.getLodCount();
    state.finestResidentLevel += mesh.getFinestResidentLevel();
    state.streaming = state.streaming || mesh.getResidentLevelsStatus() == vke::ResidentLevelsStatus::changing;
  };

  if (!m_rig)
  {
    state.mesh = m_object->getModel().get();
    add(*m_object->getModel());
    return state;
  }

  state.mesh = m_rig->getRiggedModel().get();
  for (const auto& part : m_rig->getRiggedModel()->getParts())
  {
    add(*part.model);
  }

  return state;
}

void ModelPreview::requestFrames()
{
  const auto renderer = m_assetCache->getRenderer();
  const auto mesh = meshState();
  auto& camera = m_preview.camera();

  const auto& levelOfDetail = renderer->getRenderingManager()->getLevelOfDetail();

  PreviewLook look{
    .model = m_model,
    .mesh = mesh.mesh,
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
    .meshLodCount = mesh.lodCount,
    .meshFinestResidentLevel = mesh.finestResidentLevel,
    .clip = {}
  };

  if (m_clip)
  {
    look.clip = m_clip->clip;
    look.clipPhase = m_clip->phase;
    look.registryVersion = m_assetCache->getAssetRegistry()->getVersion();
  }

  if (const auto frames = m_gate.frames(look, mesh.streaming))
  {
    m_preview.view()->requestRender(frames);
  }
}

bool drawModelViewBox(ModelPreview* const preview, const GpuAssetCache& assetCache, const uuids::uuid& model,
                      const AssetType type, const std::optional<ClipPreview>& clip)
{
  const float scale = assetCache.getRenderer()->getWindow()->getContentScale();
  const float boxW = ImGui::GetContentRegionAvail().x;
  const float boxH = std::min(boxW, 200.0f * scale);

  if (preview && preview->show(model, boxW, boxH, clip))
  {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::t3);
    ImGui::TextWrapped("Drag to orbit, scroll to zoom, double-click to reset");
    ImGui::PopStyleColor();
    return true;
  }

  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1(p0.x + boxW, p0.y + boxH);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p0, p1, theme::u32(theme::inset), 8.0f);
  gc::drawThumb(dl, p0, p1, 0, assetDisplay::icon(type), assetDisplay::color(type), 8.0f);
  dl->AddRect(p0, p1, theme::u32(theme::line), 8.0f);
  ImGui::Dummy(ImVec2(boxW, boxH));
  return false;
}
