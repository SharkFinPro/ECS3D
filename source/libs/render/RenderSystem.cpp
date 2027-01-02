#include "RenderSystem.h"
#include "ModelSurface.h"
#include "GpuAssetCache.h"
#include "Billboard.h"
#include "CapsuleGizmo.h"
#include "CylinderGizmo.h"
#include "FogConversion.h"
#include "LightPlacement.h"
#include "OutlineColors.h"
#include "SkyConversion.h"
#include "TerrainSurfacePlan.h"
#include <terrain/TerrainStore.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/CameraSelection.h>
#include <objects/components/Component.h>
#include <objects/components/Transform.h>
#include <objects/components/ModelRenderer.h>
#include <objects/components/LightRenderer.h>
#include <objects/components/Camera.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/common.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/matrix.hpp>
#include <Log.h>
#include <ProfileScope.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/utilities/ParallelRanges.h>
#include <VulkanEngine/components/camera/Camera.h>
#include <VulkanEngine/components/assets/objects/RenderObject.h>
#include <VulkanEngine/components/assets/objects/RiggedObject.h>
#include <VulkanEngine/components/assets/volume/VolumeSurface.h>
#include <VulkanEngine/components/lighting/LightingManager.h>
#include <VulkanEngine/components/lighting/lights/PointLight.h>
#include <VulkanEngine/components/lighting/lights/DirectionalLight.h>
#include <VulkanEngine/components/lighting/lights/SpotLight.h>
#include <VulkanEngine/components/pipelines/implementations/common/PipelineTypes.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/renderingManager/renderer3D/MousePicker.h>
#include <VulkanEngine/components/renderingManager/renderer3D/Renderer3D.h>

namespace {
  // vke::ViewConfig's defaults, which a new view starts with; named here so the free-fly view keeps that look.
  constexpr float defaultFreeFlyFovDegrees = 45.0f;
  constexpr float defaultFreeFlyNearPlane = 0.1f;

  // The outline of a static mesh collider's triangles, or its release when collider is null or has no mesh.
  void drawStaticMeshGizmo(const std::shared_ptr<vke::VulkanEngine>& renderer, GpuAssetCache& assetCache,
                           const uuids::uuid& uuid, StaticMeshCollider* collider, const vke::ViewMask viewMask)
  {
    if (!collider || !collider->getMesh())
    {
      assetCache.dropMeshGizmo(uuid);
      return;
    }

    if (const auto gizmo = assetCache.getMeshGizmo(uuid, collider->getMesh()))
    {
      gizmo->setPosition(collider->getPosition());
      gizmo->setScale(collider->getScale());
      gizmo->setOrientationEuler(collider->getRotation());

      renderer->getRenderingManager()->getRenderer3D()->renderOutline(gizmo, colliderOutlineColor, viewMask);
    }
  }

  // A capsule outline is a cylinder between the segment's ends plus a sphere on each end, all in one color so
  // the outline mask merges them into a single silhouette. The end spheres are gizmo parts 0 and 1 and the
  // cylinder is part 2, so a capsule with no core segment needs only the first two. Returns the part count.
  std::size_t drawCapsuleGizmo(const std::shared_ptr<vke::VulkanEngine>& renderer, GpuAssetCache& assetCache,
                        const uuids::uuid& uuid, CapsuleCollider& capsule, const vke::ViewMask viewMask)
  {
    const auto [start, end] = capsule.getSegment();
    const auto layout = layoutCapsuleGizmo(start, end, capsule.getRadius());
    const auto& renderer3D = renderer->getRenderingManager()->getRenderer3D();

    for (std::size_t i = 0; i < layout.capPositions.size(); ++i)
    {
      if (const auto cap = assetCache.getColliderGizmo(uuid, "assets/models/sphere_3.glb", i))
      {
        cap->setPosition(layout.capPositions[i]);
        cap->setScale(layout.capScale);

        renderer3D->renderOutline(cap, colliderOutlineColor, viewMask);
      }
    }

    if (!layout.hasCylinder)
    {
      return layout.capPositions.size();
    }

    if (const auto cylinder = assetCache.getColliderGizmo(uuid, "assets/models/cylinder.glb", layout.capPositions.size()))
    {
      cylinder->setPosition(layout.cylinderPosition);
      cylinder->setScale(layout.cylinderScale);
      cylinder->setOrientationEuler(capsule.getRotation());

      renderer3D->renderOutline(cylinder, colliderOutlineColor, viewMask);
    }

    return layout.capPositions.size() + 1;
  }

  // The engine throws above its maximum, so the component's clamp must stay inside it.
  static_assert(LightRenderer::maxShadowSoftness <= vke::s_maxShadowFilterRadius);

  void applyShadowSettings(vke::Light& light, const LightRenderer& data, const RenderLimits& limits)
  {
    light.setCastsShadows(limitedCastsShadows(limits, data.getLightType(), data.getCastsShadows()));
    light.setShadowFilterRadius(data.getShadowSoftness());
  }
}

void RenderSystem::setView(std::shared_ptr<vke::View> view)
{
  m_view = std::move(view);
}

void RenderSystem::setTerrainStore(std::shared_ptr<const terrain::TerrainStore> terrainStore)
{
  m_terrainStore = std::move(terrainStore);
}

void RenderSystem::setParticleFrame(const ParticleFrameContext& context)
{
  m_particleFrame = context;
}

void RenderSystem::setAnimationFrame(const AnimationFrame& frame)
{
  m_animationFrame = frame;
}

void RenderSystem::setAnimationPreview(const std::optional<AnimatorPreviewPose>& preview)
{
  m_animationPreview = preview;
}

void RenderSystem::setLimits(const RenderLimits& limits)
{
  m_limits = limits;
}

void RenderSystem::limitParticles(const GpuAssetCache& assetCache)
{
  // Last frame's camera where the app moves it after this update.
  const glm::vec3 camera = m_limits.particleDistance > 0.0f
    ? glm::vec3(glm::inverse(viewParams(assetCache).view)[3])
    : glm::vec3(0.0f);

  m_particleBridge.setLimits(m_limits.particleAmount, m_limits.particleDistance, camera);
}

std::optional<ParticlePreviewStatus> RenderSystem::particlePreviewStatus(const uuids::uuid& emitter) const
{
  return m_particleBridge.previewStatus(emitter);
}

ScenePreviewOverlay& RenderSystem::scenePreview()
{
  return m_scenePreview;
}

void RenderSystem::setSceneViewMask(const vke::ViewMask mask)
{
  m_sceneViewMask = mask;
}

vke::ViewMask RenderSystem::sceneViewMask() const
{
  return m_sceneViewMask;
}

void RenderSystem::setViewer(const std::optional<PlayerViewer<vke::ViewMask>>& viewer)
{
  m_viewer = viewer;
}

void RenderSystem::drawIsolatedParticleEffect(GpuAssetCache& assetCache, const std::optional<uuids::uuid>& effect,
                                              const ParticlePreviewOverride& preview, const vke::ViewMask viewMask)
{
  m_particleBridge.updateIsolated(effect, assetCache, preview, viewMask);
}

std::optional<ParticlePreviewStatus> RenderSystem::isolatedParticleStatus() const
{
  return m_particleBridge.isolatedStatus();
}

namespace {
  // Scene entries a worker prepares at a time.
  constexpr uint32_t preparedEntryGrain = 256;
  // Posing a rig takes far longer than any other entry.
  constexpr uint32_t riggedEntryGrain = 16;

  template <typename RenderObject>
  void pushModelState(RenderObject& renderObject, const bool pushesTransform, const Transform& transform,
                      const ModelRenderer& modelRenderer)
  {
    if (pushesTransform)
    {
      renderObject.setPosition(transform.getPosition());
      renderObject.setScale(transform.getScale());
      renderObject.setOrientationEuler(transform.getRotation());
    }

    renderObject.setReflectivity(modelRenderer.getReflectivity());
    renderObject.setRefractivity(modelRenderer.getRefractivity());
    renderObject.setIndexOfRefraction(modelRenderer.getIndexOfRefraction());
    pushModelSurface(renderObject, modelRenderer);
  }
}

void RenderSystem::prepareEntry(const std::size_t index, GpuAssetCache& assetCache, RenderComponents& previewStorage,
                                const std::span<const uuids::uuid> highlightUUIDs)
{
  const auto& entry = m_renderScene.entries()[index];
  const auto& components = RenderSceneCache::previewed(entry, &m_scenePreview, previewStorage);
  const auto transform = components.transform;
  auto& prepared = m_preparedEntries[index];

  prepared = {};

  if (!transform)
  {
    return;
  }

  prepared.highlighted = std::ranges::find(highlightUUIDs, entry.uuid) != highlightUUIDs.end();
  prepared.rendersCollider = rendersCollider(components, prepared.highlighted);

  prepareModel(entry, components, assetCache, prepared);

  prepared.needsVisit = entryNeedsVisit(components, prepared, !m_renderScene.repeatedUuids().empty(),
                                        assetCache.holdsColliderGizmo(entry.uuid));
}

void RenderSystem::prepareModel(const RenderSceneCache::Entry& entry, const RenderComponents& components,
                                GpuAssetCache& assetCache,
                                PreparedEntry<vke::RenderObject, vke::ViewMask>& prepared)
{
  const auto modelRenderer = components.modelRenderer;
  if (!modelRenderer || !modelRenderer->getShouldRender() || !modelRenderer->canRender())
  {
    return;
  }

  prepared.viewsFollowOwner = m_viewer && modelRenderer->getVisibility().hiddenFromOwnCamera;
  prepared.views = drawnViews(modelRenderer->getVisibility(), *entry.object, m_viewer, m_sceneViewMask);

  if (!prepared.views)
  {
    return;
  }

  // Another entry of the uuid may rebuild the cached render object before this one's turn, so this one asks for it
  // only then.
  if (entry.repeatsUuid)
  {
    prepared.resolvesModel = true;
    return;
  }

  const auto reusable = assetCache.findReusableRenderObject(entry.uuid, modelRenderer->getModelUUID(),
                                                            modelRenderer->getTextureUUID(),
                                                            modelRenderer->getSpecularMapUUID());

  if (!reusable.renderObject && !reusable.rig)
  {
    prepared.resolvesModel = true;
    return;
  }

  const bool pushesTransform = reusable.transformPush->needsPush(m_renderScene.transformPushID(entry, components));

  if (reusable.rig)
  {
    pushRigState(**reusable.rig, reusable.playback, modelRenderer->getModelUUID(), pushesTransform, entry.uuid,
                 components, assetCache);
    prepared.rig = reusable.rig;
    return;
  }

  pushModelState(**reusable.renderObject, pushesTransform, *components.transform, *modelRenderer);
  prepared.renderObject = reusable.renderObject;
  prepared.object = reusable.renderObject->get();
}

// The entries are spread over the renderer's workers, as each writes only what its uuid owns (see prepareEntry in
// the header). Whatever is shared between entries (the submission lists, the lights, an asset to resolve) is left to
// variableUpdate, which takes the entries in order.
void RenderSystem::prepareEntries(GpuAssetCache& assetCache, const std::span<const uuids::uuid> highlightUUIDs)
{
  const auto& entries = m_renderScene.entries();

  const auto redo = m_redo.indices();

  m_preparedEntries.resize(entries.size());

  const auto pool = assetCache.getRenderer()->getAssetManager()->getJobPool();

  // Around the ranges, as the workers have no lane to record into.
  ECS3D_PROFILE_SCOPE("Entry prep");

  vke::parallelRanges(pool.get(), static_cast<uint32_t>(redo.size()), m_drewRigs ? riggedEntryGrain : preparedEntryGrain,
                      [&](const uint32_t begin, const uint32_t end)
  {
    RenderComponents previewStorage;

    for (uint32_t i = begin; i < end; ++i)
    {
      if (!entries[redo[i]].repeatsUuid)
      {
        prepareEntry(redo[i], assetCache, previewStorage, highlightUUIDs);
      }
    }
  });

  // A preview's components belong to the uuid, so entries repeating one set their owner after the workers. A scene
  // with any redoes every entry, so all of them are due.
  RenderComponents previewStorage;

  for (const auto index : m_renderScene.repeatedUuids())
  {
    prepareEntry(index, assetCache, previewStorage, highlightUUIDs);
  }
}

void RenderSystem::listEntriesToRedo(const ObjectManager& objectManager, const GpuAssetCache& assetCache,
                                     const std::span<const uuids::uuid> highlightUUIDs)
{
  const EntryInputs inputs{ &assetCache, assetCache.getResetCount(), m_scenePreview.revision(),
                            assetCache.getRigRevision(), m_viewer, m_sceneViewMask };
  // Collected every frame, so that the next one starts from here.
  const bool named = m_entryChanges.collect(objectManager, m_renderScene);
  const bool sameHighlights = std::ranges::equal(m_highlighted, highlightUUIDs);

  if (named && sameHighlights && inputs == m_entryInputs && m_renderScene.repeatedUuids().empty())
  {
    m_redo.redoChanged(m_entryChanges.changed());
  }
  else
  {
    m_redo.redoAll(m_renderScene.entries().size());
  }

  m_entryInputs = inputs;
  m_highlighted.assign(highlightUUIDs.begin(), highlightUUIDs.end());
}

template <typename Visit>
void RenderSystem::gatherEntries(Visit&& visit)
{
  if (m_redo.isAll())
  {
    m_batch.gatherAll(std::span{ m_preparedEntries }, visit);
  }
  else
  {
    m_batch.gather(std::span{ m_preparedEntries }, m_redo.indices(), visit);
  }

  m_redo.settle(std::span{ std::as_const(m_preparedEntries) });
}

vke::BatchedSubmission ToBatchedSubmission::operator()(const vke::ObjectSubmission& submission) const
{
  return { .object = submission.object->shared_from_this(),
           .pipelineType = submission.pipelineType,
           .viewMask = submission.viewMask,
           .pickable = submission.pickable };
}

void RenderSystem::submitModels(vke::Renderer3D& renderer3D)
{
  // The renderer borrows what renderObjects is given until render() returns. A scene that repeats a uuid may rebuild
  // its render objects every frame, so none of them is worth keeping.
  if (!m_renderScene.repeatedUuids().empty())
  {
    m_retained.reset();
    renderer3D.renderObjects(m_batch.submissions());
    return;
  }

  m_retained.sync(m_batch.submissions(), m_batch.takeChanges());

  if (m_retained.batch()->size() > 0)
  {
    renderer3D.renderBatch(m_retained.batch());
  }

  renderer3D.renderObjects(m_retained.tail());
}

void RenderSystem::submitRigs(vke::Renderer3D& renderer3D)
{
  m_drewRigs = !m_rigDraws.empty();

  for (const auto& draw : m_rigDraws)
  {
    renderer3D.renderRiggedObject(draw.rig, vke::ObjectSubmission{}.pipelineType, &m_pickSink, draw.views);
    notePickOwner(draw.rig.get(), draw.owner);
  }
}

// The later submission owns an overlap in the outline mask, so selection outlines go last to win over any collider
// gizmo outline.
void RenderSystem::outlineSelected(vke::Renderer3D& renderer3D)
{
  for (const auto& selected : m_selectionOutlines)
  {
    renderer3D.renderOutline(selected, selectionOutlineColor, m_sceneViewMask);
  }
  m_selectionOutlines.clear();

  for (const auto& draw : m_rigDraws)
  {
    if (draw.highlighted)
    {
      renderer3D.renderRiggedOutline(draw.rig, selectionOutlineColor, m_sceneViewMask);
    }
  }

  // So that a released rig is not held until the next frame.
  m_rigDraws.clear();
}

void RenderSystem::notePickOwners() const
{
  if (m_pickOwners->requestsInFlight == 0)
  {
    return;
  }

  for (std::size_t index = 0; index < m_preparedEntries.size(); ++index)
  {
    if (const auto* object = m_preparedEntries[index].object)
    {
      notePickOwner(object, m_renderScene.entries()[index].uuid);
    }
  }
}

// The models still to resolve are read in the background, and the cache starts its frame of loading.
void RenderSystem::advanceAssetLoads(GpuAssetCache& assetCache)
{
  m_modelsToResolve.clear();

  RenderComponents previewStorage;

  for (const auto index : m_redo.indices())
  {
    if (m_preparedEntries[index].resolvesModel)
    {
      const auto& entry = m_renderScene.entries()[index];
      const auto& components = RenderSceneCache::previewed(entry, &m_scenePreview, previewStorage);

      m_modelsToResolve.push_back(components.modelRenderer->getModelUUID());
    }
  }

  assetCache.advanceLoads(m_modelsToResolve);
}

void RenderSystem::addRigDraw(const std::size_t index, const std::shared_ptr<vke::RiggedObject>& rig)
{
  const auto& prepared = m_preparedEntries[index];

  m_rigDraws.push_back({ rig, *prepared.views, m_renderScene.entries()[index].uuid, prepared.highlighted });
}

void RenderSystem::pushRigState(vke::RiggedObject& rig, RigPlayback* playback, const uuids::uuid& rigModel,
                                const bool pushesTransform, const uuids::uuid& owner,
                                const RenderComponents& components, GpuAssetCache& assetCache) const
{
  pushModelState(rig, pushesTransform, *components.transform, *components.modelRenderer);

  // Without one the rig's kind is outdated, and it keeps the pose it has.
  if (playback)
  {
    assetCache.poseRig(rigModel, rig, *playback, frameFor(m_animationFrame, m_animationPreview, owner),
                       components.animator);
  }
}

std::shared_ptr<vke::RenderObject> RenderSystem::resolveDrawn(const std::size_t index,
                                                              const RenderComponents& components,
                                                              GpuAssetCache& assetCache)
{
  const auto& entry = m_renderScene.entries()[index];
  const auto modelRenderer = components.modelRenderer;
  const auto drawn = assetCache.getDrawnObject(entry.uuid, modelRenderer->getModelUUID(),
                                               modelRenderer->getTextureUUID(), modelRenderer->getSpecularMapUUID());

  if (!drawn.renderObject && !drawn.rig)
  {
    return nullptr;
  }

  const bool pushesTransform =
    assetCache.claimTransformPush(entry.uuid, m_renderScene.transformPushID(entry, components));

  if (drawn.rig)
  {
    pushRigState(*drawn.rig, drawn.playback, drawn.rigModel, pushesTransform, entry.uuid, components, assetCache);
    addRigDraw(index, drawn.rig);
  }
  else
  {
    pushModelState(*drawn.renderObject, pushesTransform, *components.transform, *modelRenderer);
  }

  return drawn.renderObject;
}

vke::RenderObject* RenderSystem::resolveModel(const std::size_t index, const RenderComponents& components,
                                              GpuAssetCache& assetCache)
{
  const auto& prepared = m_preparedEntries[index];

  if (prepared.rig)
  {
    addRigDraw(index, *prepared.rig);
    return nullptr;
  }

  if (!prepared.renderObject && !prepared.resolvesModel)
  {
    return nullptr;
  }

  const auto resolved = prepared.renderObject ? nullptr : resolveDrawn(index, components, assetCache);
  const auto& renderObject = prepared.renderObject ? *prepared.renderObject : resolved;

  // The editor's selected objects get a screen-space outline in the selection color, submitted after the loop.
  if (renderObject && prepared.highlighted)
  {
    m_selectionOutlines.push_back(renderObject);
  }

  if (renderObject && !m_renderScene.repeatedUuids().empty())
  {
    m_keptObjects.push_back(renderObject);
  }

  // The asset cache keeps a resolved object alive.
  return renderObject.get();
}

void RenderSystem::variableUpdate(const ObjectManager& objectManager, GpuAssetCache& assetCache,
                                 std::span<const uuids::uuid> highlightUUIDs)
{
  const auto renderer = assetCache.getRenderer();
  const auto lightingManager = renderer->getLightingManager();

  assetCache.applyPendingReset();
  assetCache.followRigKinds();

  m_selectionOutlines.clear();
  // The render() that drew the last batch has returned.
  m_keptObjects.clear();
  m_drawnTerrains.clear();
  m_terrainDraws.clear();
  m_terrainShadowVotes.clear();
  m_terrainSideVotes.clear();

  m_renderScene.refresh(objectManager);

  // Open sides change a surface's geometry, so every vote is in before the first surface is fetched, with the draw
  // loop's conditions.
  for (const auto index : m_renderScene.terrains())
  {
    const auto& components = m_renderScene.entries()[index].components;

    if (!components.transform)
    {
      continue;
    }

    const auto* terrainComponent = components.terrain;

    if (!terrainComponent->getTerrainUUID().is_nil() && terrainComponent->volume())
    {
      m_terrainSideVotes.vote(terrainComponent->getTerrainUUID(), terrainComponent->getOpenSides());
    }
  }

  RenderComponents previewStorage;

  const auto renderer3D = renderer->getRenderingManager()->getRenderer3D();

  listEntriesToRedo(objectManager, assetCache, highlightUUIDs);
  prepareEntries(assetCache, highlightUUIDs);

  const auto& entries = m_renderScene.entries();

  advanceAssetLoads(assetCache);

  // Called in entry order for the entries with more to do than a submission; returns the model to submit.
  const auto visit = [&](const std::size_t entryIndex) -> vke::RenderObject*
  {
    const auto& entry = entries[entryIndex];
    const auto& prepared = m_preparedEntries[entryIndex];
    const auto& components = RenderSceneCache::previewed(entry, &m_scenePreview, previewStorage);
    const auto transform = components.transform;

    if (!transform)
    {
      return nullptr;
    }

    const auto& uuid = entry.uuid;

    auto* const model = resolveModel(entryIndex, components, assetCache);

    if (const auto lightRenderer = components.lightRenderer;
        lightRenderer && canPlaceLight(lightRenderer->getLightType(), transform->getPosition()))
    {
      auto& light = m_lights[uuid];

      // Create only the kind currently in use. A LightRenderer that changes type releases the other
      // kinds' shared_ptrs here first, dropping their vke lights rather than keeping all three for as long
      // as the object exists.
      const auto lightType = lightRenderer->getLightType();

      if (lightType != LightType::point)
      {
        light.pointLight.reset();
      }

      if (lightType != LightType::spot)
      {
        light.spotLight.reset();
      }

      if (lightType != LightType::directional)
      {
        light.directionalLight.reset();
      }

      if (lightType == LightType::spot)
      {
        if (!light.spotLight)
        {
          light.spotLight = std::dynamic_pointer_cast<vke::SpotLight>(lightingManager->createSpotLight(
            glm::vec3(0), lightRenderer->getColor(), lightRenderer->getAmbient(), lightRenderer->getDiffuse(), lightRenderer->getSpecular()));
        }
      }
      else if (lightType == LightType::directional)
      {
        if (!light.directionalLight)
        {
          light.directionalLight = std::dynamic_pointer_cast<vke::DirectionalLight>(
            lightingManager->createDirectionalLight(guardDirection(lightRenderer->getDirection(), glm::vec3(0.0f, -1.0f, 0.0f)),
                                                    lightRenderer->getColor(), lightRenderer->getAmbient(),
                                                    lightRenderer->getDiffuse(), lightRenderer->getSpecular()));
        }
      }
      else if (!light.pointLight)
      {
        light.pointLight = std::dynamic_pointer_cast<vke::PointLight>(lightingManager->createPointLight(
          glm::vec3(0), lightRenderer->getColor(), lightRenderer->getAmbient(), lightRenderer->getDiffuse(), lightRenderer->getSpecular()));
      }

      // Push the data values into the engine light each frame (data is the source of truth), then
      // position it from the transform and submit the active one.
      if (lightType == LightType::spot)
      {
        light.spotLight->setColor(lightRenderer->getColor());
        light.spotLight->setAmbient(lightRenderer->getAmbient());
        light.spotLight->setDiffuse(lightRenderer->getDiffuse());
        light.spotLight->setSpecular(lightRenderer->getSpecular());
        light.spotLight->setDirection(guardDirection(lightRenderer->getDirection(), glm::vec3(0.0f, -1.0f, 0.0f)));
        light.spotLight->setConeAngle(lightRenderer->getConeAngle());
        light.spotLight->setPosition(transform->getPosition());
        light.spotLight->setRange(lightRenderer->getRange());

        applyShadowSettings(*light.spotLight, *lightRenderer, m_limits);

        lightingManager->renderLight(light.spotLight, m_sceneViewMask);
      }
      else if (lightType == LightType::directional)
      {
        light.directionalLight->setColor(lightRenderer->getColor());
        light.directionalLight->setAmbient(lightRenderer->getAmbient());
        light.directionalLight->setDiffuse(lightRenderer->getDiffuse());
        light.directionalLight->setSpecular(lightRenderer->getSpecular());
        light.directionalLight->setDirection(guardDirection(lightRenderer->getDirection(), glm::vec3(0.0f, -1.0f, 0.0f)));
        light.directionalLight->setShadowDistance(limitedShadowDistance(m_limits, lightRenderer->getShadowDistance()));

        applyShadowSettings(*light.directionalLight, *lightRenderer, m_limits);

        lightingManager->renderLight(light.directionalLight, m_sceneViewMask);
      }
      else
      {
        light.pointLight->setColor(lightRenderer->getColor());
        light.pointLight->setAmbient(lightRenderer->getAmbient());
        light.pointLight->setDiffuse(lightRenderer->getDiffuse());
        light.pointLight->setSpecular(lightRenderer->getSpecular());
        light.pointLight->setPosition(transform->getPosition());
        light.pointLight->setRange(lightRenderer->getRange());

        applyShadowSettings(*light.pointLight, *lightRenderer, m_limits);

        lightingManager->renderLight(light.pointLight, m_sceneViewMask);
      }
    }

    // Collider debug gizmo: draw the collider's shape (offset by its local transform) as an
    // outline only, so the object inside stays visible, when its render flag is on.
    std::size_t gizmoParts = 0;
    bool drawsHullGizmo = false;
    if (!prepared.rendersCollider)
    {
      // No collider of the object asks for its gizmo, as prepareEntries read.
    }
    else if (const auto box = components.box; box && box->getRenderCollider())
    {
      if (const auto gizmo = assetCache.getColliderGizmo(uuid, "assets/models/cube_1x1x1.glb"))
      {
        gizmo->setPosition(box->getPosition());
        gizmo->setScale(box->getScale());
        gizmo->setOrientationEuler(box->getRotation());

        renderer->getRenderingManager()->getRenderer3D()->renderOutline(gizmo, colliderOutlineColor, m_sceneViewMask);
      }

      gizmoParts = 1;
    }
    else if (const auto sphere = components.sphere; sphere && sphere->getRenderCollider())
    {
      if (const auto gizmo = assetCache.getColliderGizmo(uuid, "assets/models/sphere_3.glb"))
      {
        gizmo->setPosition(sphere->getPosition());
        gizmo->setScale(glm::vec3(sphere->getRadius()));

        renderer->getRenderingManager()->getRenderer3D()->renderOutline(gizmo, colliderOutlineColor, m_sceneViewMask);
      }

      gizmoParts = 1;
    }
    else if (const auto capsule = components.capsule; capsule && capsule->getRenderCollider())
    {
      gizmoParts = drawCapsuleGizmo(renderer, assetCache, uuid, *capsule, m_sceneViewMask);
    }
    else if (const auto cylinder = components.cylinder; cylinder && cylinder->getRenderCollider())
    {
      const auto layout = layoutCylinderGizmo(cylinder->getWorldSupport());

      if (const auto gizmo = assetCache.getColliderGizmo(uuid, "assets/models/cylinder.glb"))
      {
        gizmo->setPosition(layout.position);
        gizmo->setScale(layout.scale);
        gizmo->setOrientationEuler(cylinder->getRotation());

        renderer->getRenderingManager()->getRenderer3D()->renderOutline(gizmo, colliderOutlineColor, m_sceneViewMask);
      }

      gizmoParts = 1;
    }
    else if (const auto convex = components.convexMesh; convex && convex->getRenderCollider())
    {
      drawsHullGizmo = true;

      if (const auto gizmo = assetCache.getHullGizmo(uuid, convex->getHull()))
      {
        gizmo->setPosition(convex->getPosition());
        gizmo->setScale(convex->getScale());
        gizmo->setOrientationEuler(convex->getRotation());

        renderer->getRenderingManager()->getRenderer3D()->renderOutline(gizmo, colliderOutlineColor, m_sceneViewMask);
      }
    }

    assetCache.trimColliderGizmo(uuid, gizmoParts);
    drawStaticMeshGizmo(renderer, assetCache, uuid,
                        prepared.rendersCollider ? components.staticMesh : nullptr, m_sceneViewMask);

    if (!drawsHullGizmo)
    {
      assetCache.dropHullGizmo(uuid);
    }

    if (const auto terrainComponent = components.terrain;
        terrainComponent && !terrainComponent->getTerrainUUID().is_nil())
    {
      if (const auto volume = terrainComponent->volume())
      {
        const auto& terrainUUID = terrainComponent->getTerrainUUID();

        const auto description = m_terrainStore ? m_terrainStore->description(terrainUUID) : nullptr;
        const std::span<const terrain::TerrainMaterial> palette =
          description ? std::span<const terrain::TerrainMaterial>(description->palette)
                      : std::span<const terrain::TerrainMaterial>();

        if (const auto surface = assetCache.getTerrainSurface(terrainUUID, volume,
                                                            m_terrainSideVotes.openSides(terrainUUID), palette))
        {
          m_terrainDraws.push_back({
            surface,
            terrain::terrainModelMatrix(transform->getPosition(), transform->getOrientation()),
            uuid,
            terrainUUID
          });
          m_terrainShadowVotes.vote(terrainUUID, terrainComponent->getCastShadows());
        }

        m_drawnTerrains.insert(terrainUUID);
      }
    }

    return model;
  };

  gatherEntries(visit);

  submitModels(*renderer3D);
  submitRigs(*renderer3D);
  notePickOwners();

  assetCache.trimTerrainSurfaces(m_drawnTerrains);

  for (const auto& draw : m_terrainDraws)
  {
    draw.surface->setCastsShadows(m_terrainShadowVotes.castsShadows(draw.terrainUUID));
    renderer3D->renderVolumeSurface(draw.surface, draw.model, &m_pickSink, m_sceneViewMask);
    notePickOwner(draw.surface.get(), draw.objectUUID);
  }

  outlineSelected(*renderer3D);

  for (const auto& draw : m_terrainDraws)
  {
    if (std::ranges::find(highlightUUIDs, draw.objectUUID) != highlightUUIDs.end())
    {
      renderer3D->renderOutline(draw.surface, draw.model, selectionOutlineColor, m_sceneViewMask);
    }
  }
  m_terrainDraws.clear();

  const Environment* environment = nullptr;

  if (const auto* entry = m_renderScene.firstEnvironment())
  {
    environment = RenderSceneCache::previewed(*entry, &m_scenePreview, previewStorage).environment;
  }

  if (m_view)
  {
    m_view->setSkySettings(environment ? toRendererSky(environment->getSky()) : vke::SkySettings{});

    // Only the fog is the scene's; the rest is the user's preferences, which the apps set.
    auto postProcess = m_view->getPostProcessSettings();
    postProcess.fog = viewFog(environment, m_limits);
    m_view->setPostProcessSettings(postProcess);
  }

  limitParticles(assetCache);

  // Particle systems submitted after the compute is recorded are ignored, so they go in before render().
  m_particleBridge.update(m_renderScene, assetCache, highlightUUIDs, m_particleFrame, m_sceneViewMask,
                          &m_scenePreview, m_viewer);

  pruneRemovedObjects(assetCache);
}

// Releases every render resource keyed by a uuid no longer in the scene (object deleted, scene switched, project
// reloaded) - otherwise these caches grow for the life of the process, and a stale light stays alive forever. No wait
// is needed for frames in flight: a vke light owns no GPU resource, and a dropped RenderObject retires what they may
// still use to the engine's deferred queue. Every per-uuid cache is filled only for uuids of the cache's entries, so
// the set is gathered only when those are.
void RenderSystem::pruneRemovedObjects(GpuAssetCache& assetCache)
{
  if (m_liveRebuildCount == m_renderScene.rebuildCount())
  {
    return;
  }

  m_liveRebuildCount = m_renderScene.rebuildCount();
  m_liveObjects.beginFrame();

  for (const auto& entry : m_renderScene.entries())
  {
    if (entry.components.transform)
    {
      m_liveObjects.add(entry.uuid);
    }
  }

  if (m_liveObjects.endFrame())
  {
    const auto& liveUUIDs = m_liveObjects.liveUUIDs();

    std::erase_if(m_lights, [&liveUUIDs](const auto& entry) { return !liveUUIDs.contains(entry.first); });

    assetCache.pruneStale(liveUUIDs);
  }
}

void RenderSystem::drawLightGizmos(const ObjectManager& objectManager, GpuAssetCache& assetCache,
                                   std::span<const uuids::uuid> highlightUUIDs)
{
  const auto renderer = assetCache.getRenderer();
  const auto renderer3D = renderer->getRenderingManager()->getRenderer3D();
  const auto [view, fovDegrees, nearPlane, farPlane] = viewParams(assetCache);
  const glm::quat orientation = billboardOrientation(view);

  m_renderScene.refresh(objectManager);
  RenderComponents previewStorage;

  for (const auto index : m_renderScene.lights())
  {
    const auto& entry = m_renderScene.entries()[index];
    const auto* object = entry.object;
    const auto& components = RenderSceneCache::previewed(entry, &m_scenePreview, previewStorage);
    const auto transform = components.transform;

    if (!transform || !components.lightRenderer)
    {
      continue;
    }

    const glm::vec3 position = transform->getPosition();
    const auto size = billboardWorldSize(view, position, fovDegrees, nearPlane, lightGizmoScreenFraction);

    if (!size)
    {
      continue;
    }

    const auto uuid = object->getUUID();
    const auto gizmo = assetCache.getLightGizmo(uuid);

    if (!gizmo)
    {
      continue;
    }

    gizmo->setPosition(position);
    gizmo->setOrientationQuat(orientation);
    gizmo->setScale(*size);

    // A pick of the sprite names the light's object, so the editor selects the light the way it selects a model.
    renderer3D->renderPickableObject(gizmo, vke::PipelineType::texturedPlane, m_sceneViewMask);
    notePickOwner(gizmo.get(), uuid);

    if (std::ranges::find(highlightUUIDs, uuid) != highlightUUIDs.end())
    {
      renderer3D->renderOutline(gizmo, selectionOutlineColor, m_sceneViewMask);
    }
  }
}

void RenderSystem::setShownScene(const uuids::uuid& projectLoad, const uuids::uuid& scene)
{
  m_cameraCut.showScene(projectLoad, scene);
}

void RenderSystem::noteCamera(const std::optional<uuids::uuid>& camera)
{
  if (m_cameraCut.observe(camera) && m_view)
  {
    m_view->resetMotionHistory();
  }
}

void RenderSystem::updateCamera(const ObjectManager& objectManager, GpuAssetCache& assetCache,
                                const std::optional<uuids::uuid>& cameraObject)
{
  const auto renderer = assetCache.getRenderer();

  // When a specific camera object is requested (a client's own player camera), only it is considered.
  if (const auto object = findActiveCamera(objectManager, cameraObject))
  {
    if (const auto cameraView = cameraViewOf(*object))
    {
      // Take over from the built-in free-fly camera (the engine leaves a disabled camera's view pose alone, so
      // this pose sticks).
      renderer->getCamera()->disable();
      if (m_view)
      {
        m_view->setCameraParameters(cameraView->position, cameraView->view);
      }
      applyProjection({ cameraView->fov, cameraView->nearPlane, cameraView->farPlane });
      noteCamera(object->getUUID());

      m_freeFlyActive = false;
      m_componentCameraView = cameraView->view;
      return;
    }
  }

  // No active component camera in the scene - hand control back to the built-in free-fly camera.
  enableFreeFlyCamera(renderer);
}

void RenderSystem::applyProjection(const ProjectionParams& params)
{
  if (m_appliedProjection == params || m_rejectedProjection == params)
  {
    return;
  }

  if (!m_view)
  {
    return;
  }

  try
  {
    m_view->setProjectionParameters(params.fov, params.nearPlane, params.farPlane);
    m_appliedProjection = params;
    m_rejectedProjection.reset();
  }
  catch (const std::invalid_argument& e)
  {
    Log::warn(LogCategory::engine, "Rejected camera projection (fov=" + std::to_string(params.fov) +
      ", near=" + std::to_string(params.nearPlane) + ", far=" + std::to_string(params.farPlane) + "): " + e.what());
    m_rejectedProjection = params;
  }
}

void RenderSystem::enableFreeFlyCamera(const std::shared_ptr<vke::VulkanEngine>& renderer)
{
  // Hand the view back to the built-in free-fly camera. The engine copies an enabled camera's pose into the
  // view each frame, so enabling it is enough.
  const auto camera = renderer->getCamera();

  if (!camera->isEnabled())
  {
    camera->enable();
  }

  // Always reconciled, even when the camera itself was already enabled, so switching back from a
  // component camera (which may have changed the projection) still resets it.
  applyProjection({ defaultFreeFlyFovDegrees, defaultFreeFlyNearPlane, m_freeFlyFarPlane });
  noteCamera(std::nullopt);

  m_freeFlyActive = true;
}

void RenderSystem::setFreeFlyFarPlane(const float farPlane)
{
  m_freeFlyFarPlane = farPlane;
}

void RenderSystem::useFreeFlyCamera(GpuAssetCache& assetCache)
{
  enableFreeFlyCamera(assetCache.getRenderer());
}

void RenderSystem::setGridVisible(GpuAssetCache& assetCache, const bool visible)
{
  const auto renderer3D = assetCache.getRenderer()->getRenderingManager()->getRenderer3D();

  if (visible)
  {
    renderer3D->enableGrid();
  }
  else
  {
    renderer3D->disableGrid();
  }
}

void RenderSystem::notePickOwner(const void* drawn, const uuids::uuid& owner) const
{
  if (m_pickOwners->requestsInFlight > 0)
  {
    m_pickOwners->owners.try_emplace(drawn, owner);
  }
}

void RenderSystem::requestPick(GpuAssetCache& assetCache, std::function<void(std::optional<uuids::uuid>)> onPicked)
{
  const auto picker = assetCache.getRenderer()->getRenderingManager()->getRenderer3D()->getMousePicker();

  ++m_pickOwners->requestsInFlight;

  picker->requestPick([state = m_pickOwners, onPicked = std::move(onPicked)](const std::optional<vke::PickResult>& result)
  {
    std::optional<uuids::uuid> owner;

    if (result.has_value())
    {
      const void* drawn = result->renderObject ? static_cast<const void*>(result->renderObject.get())
                          : result->riggedObject ? static_cast<const void*>(result->riggedObject.get())
                                                 : static_cast<const void*>(result->volumeSurface.get());

      if (const auto it = state->owners.find(drawn); it != state->owners.end())
      {
        owner = it->second;
      }
    }

    if (--state->requestsInFlight == 0)
    {
      state->owners.clear();
    }

    onPicked(owner);
  });
}

RenderSystem::ViewParams RenderSystem::viewParams(const GpuAssetCache& assetCache) const
{
  const auto renderer = assetCache.getRenderer();

  const glm::mat4 view = m_freeFlyActive ? renderer->getCamera()->getViewMatrix() : m_componentCameraView;

  const auto projection = m_appliedProjection.value_or(
    ProjectionParams{ defaultFreeFlyFovDegrees, defaultFreeFlyNearPlane, m_freeFlyFarPlane });

  return { view, projection.fov, projection.nearPlane, projection.farPlane };
}
