#include "GpuAssetCache.h"
#include "HullGizmoMesh.h"
#include <objects/components/collisions/TriangleMesh.h>
#include "ModelPreload.h"
#include "TerrainSurfacePlan.h"
#include "TerrainVolumeSource.h"
#include <assets/AssetRegistry.h>
#include <ProjectPaths.h>
#include <Log.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/pipelines/implementations/vertexInputs/Vertex.h>
#include <VulkanEngine/components/assets/objects/Model.h>
#include <VulkanEngine/components/assets/objects/ModelFile.h>
#include <VulkanEngine/components/assets/objects/RenderObject.h>
#include <VulkanEngine/components/assets/objects/RiggedModel.h>
#include <VulkanEngine/components/assets/objects/RiggedModelFile.h>
#include <VulkanEngine/components/assets/objects/RiggedObject.h>
#include <VulkanEngine/components/assets/textures/Texture2D.h>
#include <VulkanEngine/components/assets/volume/VolumeSource.h>
#include <VulkanEngine/components/assets/volume/VolumeSurface.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/renderer3D/MousePicker.h>
#include <VulkanEngine/components/renderingManager/renderer3D/Renderer3D.h>
#include <VulkanEngine/utilities/JobPool.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
  // What MeshGizmoCache gives up its models and render objects to.
  [[nodiscard]] auto gizmoReleaser(const std::shared_ptr<vke::VulkanEngine>& renderer)
  {
    return [&renderer](auto resource) { renderer->getAssetManager()->release(std::move(resource)); };
  }

  // Until a frame has been measured.
  constexpr double firstLoadBudgetSeconds = 0.008;

  // Ahead of a terrain's first build, which is below 0, and behind the frame's own parallel loops.
  constexpr int modelReadPriority = 0;

  double steadySeconds()
  {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }

  // Throws for a path that leaves the project folder.
  std::string assetFilePath(const std::filesystem::path& projectRoot, const std::string& recordPath)
  {
    const auto resolved = resolveAssetPath(projectRoot, recordPath);
    if (!resolved)
    {
      throw std::runtime_error("asset path leaves the project folder");
    }

    return resolved->string();
  }
}

GpuAssetCache::GpuAssetCache(std::shared_ptr<vke::VulkanEngine> renderer, const AssetRegistry* assetRegistry)
  : m_renderer(std::move(renderer)), m_assetRegistry(assetRegistry),
    m_budget(firstLoadBudgetSeconds, steadySeconds), m_rigs(m_renderer, assetRegistry, m_budget)
{
  // Both apps build their cache once from the renderer, and RenderSystem::requestPick is the only pick path.
  m_renderer->getRenderingManager()->getRenderer3D()->getMousePicker()->setPickMode(vke::PickMode::onRequest);
}

std::shared_ptr<vke::VulkanEngine> GpuAssetCache::getRenderer() const
{
  return m_renderer;
}

const AssetRegistry* GpuAssetCache::getAssetRegistry() const
{
  return m_assetRegistry;
}

void GpuAssetCache::setProjectRoot(std::filesystem::path projectRoot)
{
  if (projectRoot != m_projectRoot)
  {
    m_projectRoot = std::move(projectRoot);
    m_resetPending = true;
  }
}

void GpuAssetCache::requestAssetReset()
{
  m_resetPending = true;
}

const std::filesystem::path& GpuAssetCache::getProjectRoot() const
{
  return m_projectRoot;
}

std::string GpuAssetCache::resolveRecordPath(const std::string& recordPath) const
{
  return assetFilePath(m_projectRoot, recordPath);
}

std::shared_ptr<vke::Model> GpuAssetCache::getModel(const uuids::uuid& uuid)
{
  const auto record = m_assetRegistry->getByUUIDOfType(uuid, AssetType::Model);
  if (!record)
  {
    return nullptr;
  }

  return m_models.get(uuids::to_string(uuid), record->path + " (" + uuids::to_string(uuid) + ")", [this, &record] {
    return m_budget.run([this, &record] {
      return m_renderer->getAssetManager()->loadModel(resolveRecordPath(record->path).c_str());
    });
  });
}

std::shared_ptr<vke::RiggedModel> GpuAssetCache::getRiggedModel(const uuids::uuid& uuid)
{
  const auto record = m_assetRegistry->getByUUIDOfType(uuid, AssetType::Model);
  if (!record)
  {
    return nullptr;
  }

  return m_rigs.load(uuid, record->path + " (" + uuids::to_string(uuid) + ")", [this, &record] {
    return RigAssetCache::read(resolveRecordPath(record->path));
  });
}

GpuAssetCache::ModelRead GpuAssetCache::readModel(const std::filesystem::path& projectRoot,
                                                  const std::string& recordPath, const bool rig)
{
  ModelRead read{ .asRig = rig };

  try
  {
    const auto path = assetFilePath(projectRoot, recordPath);

    if (rig)
    {
      read.rig = std::make_shared<vke::RiggedModelFile>(RigAssetCache::read(path));
    }
    else
    {
      read.model = std::make_shared<vke::ModelFile>(vke::AssetManager::readModelFile(path.c_str()));
    }
  }
  catch (...)
  {
    read.failure = std::current_exception();
  }

  return read;
}

void GpuAssetCache::requestModelReads(const std::span<const uuids::uuid> modelUUIDs)
{
  const auto picked = pickModelsToRead(modelUUIDs,
    [this](const uuids::uuid& uuid) { return m_requestedModels.contains(uuid); },
    [this](const uuids::uuid& uuid) { return m_assetRegistry->getByUUIDOfType(uuid, AssetType::Model); });

  if (picked.empty())
  {
    return;
  }

  for (const auto& model : picked)
  {
    m_requestedModels.insert(model.uuid);
    requestModelRead(model);
  }
}

void GpuAssetCache::requestModelRead(const ModelToRead& model)
{
  const bool rig = m_rigs.isRig(model.uuid);

  // getModel or getRiggedModel may have loaded it already.
  if (rig ? m_rigs.wasLoaded(model.uuid) : m_models.has(model.key))
  {
    return;
  }

  const auto pool = m_renderer->getAssetManager()->getJobPool();
  // Half the workers, as the engine's level-of-detail builder takes, so the frame keeps the rest.
  const std::size_t maxReaders = pool ? std::max(pool->workerCount() / 2, 1u) : 1;

  // The job has its own copies: it must not touch the cache.
  m_modelReads.request(model.uuid, model.recordPath + " (" + model.key + ")",
    [root = m_projectRoot, path = model.recordPath, rig] { return readModel(root, path, rig); },
    maxReaders,
    [&pool](auto job) {
      if (pool)
      {
        pool->submit(std::move(job), modelReadPriority);
      }
      else
      {
        job();
      }
    });
}

void GpuAssetCache::takeModelRead(const uuids::uuid& uuid, const std::string& label, ModelRead read)
{
  // The kind changed during the read. Asked for again at once, so that nothing reads the file on this thread.
  if (!readMatchesKind(read.asRig, m_rigs.isRig(uuid)))
  {
    if (const auto record = m_assetRegistry->getByUUIDOfType(uuid, AssetType::Model))
    {
      requestModelRead({ uuid, uuids::to_string(uuid), record->path });
    }
    return;
  }

  const auto rethrow = [&read] {
    if (read.failure)
    {
      std::rethrow_exception(read.failure);
    }
  };

  if (read.asRig)
  {
    static_cast<void>(m_rigs.load(uuid, label, [&read, &rethrow] {
      rethrow();
      return std::move(*read.rig);
    }));
    return;
  }

  static_cast<void>(m_models.get(uuids::to_string(uuid), label, [this, &read, &rethrow] {
    return m_budget.run([this, &read, &rethrow] {
      rethrow();
      return m_renderer->getAssetManager()->loadModel(std::move(*read.model));
    });
  }));
}

void GpuAssetCache::setSceneCovered(const bool covered)
{
  m_sceneCovered = covered;
}

void GpuAssetCache::advanceLoads(const std::span<const uuids::uuid> modelUUIDs)
{
  const double now = steadySeconds();
  const double limit = m_renderer->getRenderingManager()->getFrameRateLimit();
  m_budget.beginFrame(m_lastAdvance ? loadBudgetSeconds(now - *m_lastAdvance, m_budget.used(),
                                                        limit > 0.0 ? 1.0 / limit : 0.0,
                                                        m_sceneCovered ? coveredMinLoadBudgetSeconds
                                                                       : minLoadBudgetSeconds)
                                    : firstLoadBudgetSeconds);
  m_lastAdvance = now;
  m_loadsDeferred = false;

  requestModelReads(modelUUIDs);

  m_modelReads.takeFinished([this] { return m_budget.spent(); },
    [this](const uuids::uuid& uuid, const std::string& label, const auto& load) {
      takeModelRead(uuid, label, load());
    });
}

AssetLoadStatus GpuAssetCache::loadStatus() const
{
  return { m_modelReads.ready(), m_modelReads.total(), !m_loadsDeferred, m_budget.completed() };
}

std::shared_ptr<vke::Texture2D> GpuAssetCache::getTexture(const uuids::uuid& uuid)
{
  const auto record = m_assetRegistry->getByUUIDOfType(uuid, AssetType::Texture);
  if (!record)
  {
    return nullptr;
  }

  return m_textures.get(uuids::to_string(uuid), record->path + " (" + uuids::to_string(uuid) + ")", [this, &record] {
    return m_budget.run([this, &record] {
      return m_renderer->getAssetManager()->loadTexture(resolveRecordPath(record->path).c_str());
    });
  });
}

std::shared_ptr<vke::Texture2D> GpuAssetCache::findLoadedTexture(const uuids::uuid& uuid) const
{
  return m_resetPending ? nullptr : m_textures.find(uuids::to_string(uuid));
}

void GpuAssetCache::setThumbnails(std::shared_ptr<TextureThumbnails> thumbnails)
{
  m_thumbnails = std::move(thumbnails);
}

TextureThumbnails* GpuAssetCache::thumbnails() const
{
  return m_thumbnails.get();
}

std::vector<FailedAsset> GpuAssetCache::failedAssets() const
{
  const auto lookup = [this](const uuids::uuid& uuid) { return m_assetRegistry->getByUUID(uuid); };

  auto result = failedAssetList::collect(m_models.failures(), lookup);
  const auto textures = failedAssetList::collect(m_textures.failures(), lookup);
  result.insert(result.end(), textures.begin(), textures.end());
  const auto rigs = failedAssetList::collect(m_rigs.failures(), lookup);
  result.insert(result.end(), rigs.begin(), rigs.end());
  failedAssetList::sortByPath(result);
  // A model can fail both flattened and as a rig.
  result.erase(std::unique(result.begin(), result.end(),
                           [](const FailedAsset& a, const FailedAsset& b) { return a.uuid == b.uuid; }),
               result.end());

  return result;
}

std::optional<GpuAssetCache::Resolution> GpuAssetCache::resolveRenderAssets(const uuids::uuid& modelUUID,
                                                                            const uuids::uuid& textureUUID,
                                                                            const uuids::uuid& specularMapUUID)
{
  if (m_modelReads.isPending(modelUUID) || m_budget.spent())
  {
    return std::nullopt;
  }

  Resolution resolution;

  if (m_rigs.isRig(modelUUID))
  {
    resolution.rig = getRiggedModel(modelUUID);
  }
  else
  {
    resolution.assets.model = getModel(modelUUID);
  }

  if (m_budget.spent())
  {
    return std::nullopt;
  }

  resolution.assets.texture = getTexture(textureUUID);

  if (m_budget.spent())
  {
    return std::nullopt;
  }

  resolution.assets.specularMap = getTexture(specularMapUUID);

  return resolution;
}

std::string GpuAssetCache::describeAsset(const uuids::uuid& uuid, const AssetType type) const
{
  const auto id = uuids::to_string(uuid);

  if (const auto record = m_assetRegistry->getByUUIDOfType(uuid, type))
  {
    return record->path + " (" + id + ")";
  }

  return id + " (not in the asset registry)";
}

void GpuAssetCache::reportMissingAssets(const Resolution& resolved, const uuids::uuid& modelUUID,
                                        const uuids::uuid& textureUUID, const uuids::uuid& specularMapUUID)
{
  const auto report = [this](const bool missing, const uuids::uuid& uuid, const AssetType type) {
    if (missing)
    {
      m_missingAssets.report(uuids::to_string(uuid), describeAsset(uuid, type));
    }
  };

  report(!resolved.hasModel(), modelUUID, AssetType::Model);
  report(!resolved.assets.texture, textureUUID, AssetType::Texture);
  report(!resolved.assets.specularMap, specularMapUUID, AssetType::Texture);
}

GpuAssetCache::Resolution GpuAssetCache::withMissingPlaceholders(const Resolution& resolved)
{
  const auto placeholderModel = m_gizmoModels.get("assets/models/missing_model.glb", [this] {
    return m_renderer->getAssetManager()->loadModel("assets/models/missing_model.glb");
  });
  const auto placeholderTexture = m_gizmoTextures.get("assets/textures/missing_texture.png", [this] {
    return m_renderer->getAssetManager()->loadTexture("assets/textures/missing_texture.png");
  });

  if (resolved.rig)
  {
    return { withPlaceholderTextures(resolved.assets, placeholderTexture), resolved.rig };
  }

  return { withPlaceholders(resolved.assets, placeholderModel, placeholderTexture), nullptr };
}

bool GpuAssetCache::hasUUIDs(const CachedRenderObject& cached, const uuids::uuid& modelUUID,
                             const uuids::uuid& textureUUID, const uuids::uuid& specularMapUUID)
{
  return cached.modelUUID == modelUUID && cached.textureUUID == textureUUID &&
         cached.specularMapUUID == specularMapUUID;
}

GpuAssetCache::DrawnObject GpuAssetCache::keptObject(const std::pair<const uuids::uuid, CachedRenderObject>* found)
{
  return found ? drawnOf(found->second) : DrawnObject{};
}

GpuAssetCache::DrawnObject GpuAssetCache::drawnOf(const CachedRenderObject& cached)
{
  return { cached.renderObject, cached.rig, cached.rig && !cached.outdated ? cached.playback.get() : nullptr,
           cached.modelUUID };
}

void GpuAssetCache::releaseObject(CachedRenderObject& cached)
{
  const auto assetManager = m_renderer->getAssetManager();

  assetManager->release(std::move(cached.renderObject));
  assetManager->release(std::move(cached.rig));
}

GpuAssetCache::DrawnObject GpuAssetCache::storeRenderObject(const uuids::uuid& ownerUUID,
                                                            const std::array<uuids::uuid, 3>& uuids,
                                                            const Resolution& drawn, const Resolution& resolved)
{
  const auto assetManager = m_renderer->getAssetManager();

  CachedRenderObject next{ .modelUUID = uuids[0], .textureUUID = uuids[1], .specularMapUUID = uuids[2],
                           .usedPlaceholder = !resolved.complete(), .resolved = resolved };

  m_budget.run([&assetManager, &drawn, &next] {
    const auto& [model, texture, specularMap] = drawn.assets;

    if (drawn.rig)
    {
      next.rig = assetManager->loadRiggedObject(texture, specularMap, drawn.rig);
    }
    else
    {
      next.renderObject = assetManager->loadRenderObject(texture, specularMap, model);
    }
  });

  if (const auto it = m_renderObjects.find(ownerUUID); it != m_renderObjects.end())
  {
    next.playback = std::move(it->second.playback);
    releaseObject(it->second);
  }

  if (next.rig && !next.playback)
  {
    next.playback = std::make_unique<RigPlayback>();
  }

  auto& stored = m_renderObjects[ownerUUID];
  stored = std::move(next);
  m_lastFound = nullptr;

  return drawnOf(stored);
}

bool GpuAssetCache::resolvesAsBefore(const CachedRenderObject& cached, const Resolution& resolution)
{
  return cached.resolved.rig == resolution.rig &&
         canReuseAfterResolving(true, cached.resolved.assets, resolution.assets);
}

GpuAssetCache::DrawnObject GpuAssetCache::getDrawnObject(const uuids::uuid& ownerUUID,
                                                         const uuids::uuid& modelUUID,
                                                         const uuids::uuid& textureUUID,
                                                         const uuids::uuid& specularMapUUID)
{
  const auto it = m_renderObjects.find(ownerUUID);
  const bool current = it != m_renderObjects.end() && !it->second.outdated &&
                       hasUUIDs(it->second, modelUUID, textureUUID, specularMapUUID);

  // claimTransformPush asks about this owner next; elements of the map stay where they are until erased.
  m_lastFound = it != m_renderObjects.end() ? &*it : nullptr;

  const auto kept = keptObject(m_lastFound);

  if (canReuseWithoutResolving(current, current && it->second.usedPlaceholder))
  {
    return kept;
  }

  const auto resolution = resolveRenderAssets(modelUUID, textureUUID, specularMapUUID);
  if (!resolution)
  {
    // Left for a later frame: the owner keeps the look it has, if any.
    m_loadsDeferred = true;
    return kept;
  }

  if (current && resolvesAsBefore(it->second, *resolution))
  {
    return kept;
  }

  reportMissingAssets(*resolution, modelUUID, textureUUID, specularMapUUID);

  const auto drawn = withMissingPlaceholders(*resolution);
  if (!drawn.complete())
  {
    return {};
  }

  return storeRenderObject(ownerUUID, { modelUUID, textureUUID, specularMapUUID }, drawn, *resolution);
}

GpuAssetCache::ReusableRenderObject GpuAssetCache::findReusableRenderObject(const uuids::uuid& ownerUUID,
                                                                           const uuids::uuid& modelUUID,
                                                                           const uuids::uuid& textureUUID,
                                                                           const uuids::uuid& specularMapUUID)
{
  const auto it = m_renderObjects.find(ownerUUID);
  const bool current = it != m_renderObjects.end() && !it->second.outdated &&
                       hasUUIDs(it->second, modelUUID, textureUUID, specularMapUUID);

  if (!canReuseWithoutResolving(current, current && it->second.usedPlaceholder))
  {
    return {};
  }

  auto& cached = it->second;

  if (cached.rig)
  {
    return { .rig = &cached.rig, .playback = cached.playback.get(), .transformPush = &cached.transformPush };
  }

  return { .renderObject = &cached.renderObject, .transformPush = &cached.transformPush };
}

void GpuAssetCache::followRigKinds()
{
  const auto changed = m_rigs.followRegistry();
  if (changed.empty())
  {
    return;
  }

  const std::unordered_set<uuids::uuid> models(changed.begin(), changed.end());
  bool flipped = false;

  for (auto& [owner, cached] : m_renderObjects)
  {
    if (!models.contains(cached.modelUUID))
    {
      continue;
    }

    const bool outdated = isOutdatedKind(cached.rig != nullptr, m_rigs.isRig(cached.modelUUID));
    flipped = flipped || outdated != cached.outdated;
    cached.outdated = outdated;
  }

  // So that the file of the other kind is read in the background too.
  for (const auto& model : changed)
  {
    m_requestedModels.erase(model);
  }

  if (flipped)
  {
    ++m_rigRevision;
  }
}

std::uint64_t GpuAssetCache::getRigRevision() const
{
  return m_rigRevision;
}

void GpuAssetCache::poseRig(const uuids::uuid& modelUUID, vke::RiggedObject& rig, RigPlayback& playback,
                            const AnimationFrame& frame, Animator* animator)
{
  m_rigs.pose(modelUUID, rig, playback, frame, animator);
}

bool GpuAssetCache::claimTransformPush(const uuids::uuid& ownerUUID, const uint64_t worldUpdateID)
{
  if (m_lastFound && m_lastFound->first == ownerUUID)
  {
    return m_lastFound->second.transformPush.needsPush(worldUpdateID);
  }

  const auto it = m_renderObjects.find(ownerUUID);

  return it == m_renderObjects.end() || it->second.transformPush.needsPush(worldUpdateID);
}

std::shared_ptr<vke::RenderObject> GpuAssetCache::getColliderGizmo(const uuids::uuid& ownerUUID,
                                                                   const std::string& modelPath,
                                                                   const std::size_t part)
{
  if (const auto it = m_colliderGizmos.find(ownerUUID);
      it != m_colliderGizmos.end() && part < it->second.size() && it->second[part].path == modelPath)
  {
    return it->second[part].renderObject;
  }

  const auto model = m_gizmoModels.get(modelPath, [this, &modelPath] {
    return m_renderer->getAssetManager()->loadModel(modelPath.c_str());
  });
  const auto white = whiteTexture();

  if (!model || !white)
  {
    return nullptr;
  }

  auto renderObject = m_renderer->getAssetManager()->loadRenderObject(white, white, model);

  auto& parts = m_colliderGizmos[ownerUUID];
  if (parts.size() <= part)
  {
    parts.resize(part + 1);
  }
  parts[part] = { renderObject, modelPath };

  return renderObject;
}

std::shared_ptr<vke::Texture2D> GpuAssetCache::whiteTexture()
{
  return m_gizmoTextures.get("assets/textures/white.png", [this] {
    return m_renderer->getAssetManager()->loadTexture("assets/textures/white.png");
  });
}

std::shared_ptr<vke::RenderObject> GpuAssetCache::createPreviewObject(const uuids::uuid& modelUUID)
{
  const auto model = getModel(modelUUID);
  const auto white = whiteTexture();

  if (!model || !white)
  {
    return nullptr;
  }

  auto renderObject = m_renderer->getAssetManager()->loadRenderObject(white, white, model);
  renderObject->setTwoSided(model->isDoubleSided());

  return renderObject;
}

std::shared_ptr<vke::RiggedObject> GpuAssetCache::createPreviewRig(const uuids::uuid& modelUUID)
{
  // No scene may be drawn to have followed the registry.
  followRigKinds();

  if (!m_rigs.isRig(modelUUID))
  {
    return nullptr;
  }

  const auto model = getRiggedModel(modelUUID);
  const auto white = whiteTexture();

  if (!model || !white)
  {
    return nullptr;
  }

  auto rig = m_renderer->getAssetManager()->loadRiggedObject(white, white, model);
  rig->setTwoSided(model->isDoubleSided());
  rig->setAlphaCutoff(model->getAlphaCutoff());

  return rig;
}

void GpuAssetCache::trimColliderGizmo(const uuids::uuid& ownerUUID, const std::size_t partCount)
{
  const auto it = m_colliderGizmos.find(ownerUUID);
  if (it == m_colliderGizmos.end() || it->second.size() <= partCount)
  {
    return;
  }

  if (partCount == 0)
  {
    m_colliderGizmos.erase(it);
    return;
  }

  it->second.resize(partCount);
}

bool GpuAssetCache::holdsColliderGizmo(const uuids::uuid& ownerUUID) const
{
  if (m_colliderGizmos.empty() && m_hullGizmos.empty() && m_meshGizmos.empty())
  {
    return false;
  }

  return m_colliderGizmos.contains(ownerUUID) || m_hullGizmos.contains(ownerUUID) || m_meshGizmos.holds(ownerUUID);
}

void GpuAssetCache::releaseHullGizmo(CachedHullGizmo& cached)
{
  const auto assetManager = m_renderer->getAssetManager();

  if (cached.renderObject)
  {
    assetManager->release(std::move(cached.renderObject));
  }

  if (cached.model)
  {
    assetManager->release(std::move(cached.model));
  }
}

std::shared_ptr<vke::RenderObject> GpuAssetCache::getHullGizmo(const uuids::uuid& ownerUUID, const ConvexHull& hull)
{
  const auto it = m_hullGizmos.find(ownerUUID);

  if (it != m_hullGizmos.end())
  {
    if (it->second.hull.vertices == hull.vertices && it->second.hull.indices == hull.indices)
    {
      return it->second.renderObject;
    }

    releaseHullGizmo(it->second);
    m_hullGizmos.erase(it);
  }

  CachedHullGizmo cached{ nullptr, nullptr, hull };

  const auto white = m_gizmoTextures.get("assets/textures/white.png", [this] {
    return m_renderer->getAssetManager()->loadTexture("assets/textures/white.png");
  });

  if (white)
  {
    const HullGizmoMesh mesh = buildHullGizmoMesh(hull);
    std::vector<vke::Vertex> vertices(mesh.positions.size());

    for (size_t i = 0; i < vertices.size(); ++i)
    {
      vertices[i].pos = mesh.positions[i];
      vertices[i].normal = mesh.normals[i];
      vertices[i].texCoord = glm::vec2(0.0f);
    }

    // An all-degenerate hull has nothing to draw, which is not an error.
    if (!mesh.indices.empty())
    {
      try
      {
        cached.model = m_renderer->getAssetManager()->createModel(vertices, mesh.indices);
        cached.renderObject = m_renderer->getAssetManager()->loadRenderObject(white, white, cached.model);
      }
      catch (const std::exception& e)
      {
        releaseHullGizmo(cached);

        Log::warn(LogCategory::assets, std::string("Could not build the convex hull gizmo: ") + e.what());
      }
    }
  }

  // A failed or empty build is kept so it is not retried (or logged again) every frame until the hull changes.
  const auto renderObject = cached.renderObject;
  m_hullGizmos.insert_or_assign(ownerUUID, std::move(cached));

  return renderObject;
}

void GpuAssetCache::dropHullGizmo(const uuids::uuid& ownerUUID)
{
  if (const auto it = m_hullGizmos.find(ownerUUID); it != m_hullGizmos.end())
  {
    releaseHullGizmo(it->second);
    m_hullGizmos.erase(it);
  }
}

std::shared_ptr<vke::Model> GpuAssetCache::buildMeshGizmoModel(const TriangleMesh& mesh)
{
  // An outline follows the positions alone, so vertices stay shared.
  std::vector<vke::Vertex> vertices(mesh.positions().size());

  for (size_t i = 0; i < vertices.size(); ++i)
  {
    vertices[i].pos = mesh.positions()[i];
    vertices[i].normal = glm::vec3(0.0f, 1.0f, 0.0f);
    vertices[i].texCoord = glm::vec2(0.0f);
  }

  try
  {
    return m_renderer->getAssetManager()->createModel(vertices, mesh.indices());
  }
  catch (const std::exception& e)
  {
    Log::warn(LogCategory::assets, std::string("Could not build the static mesh gizmo: ") + e.what());
    return nullptr;
  }
}

std::shared_ptr<vke::RenderObject> GpuAssetCache::getMeshGizmo(const uuids::uuid& ownerUUID,
                                                               const std::shared_ptr<const TriangleMesh>& mesh)
{
  return m_meshGizmos.get(ownerUUID, mesh,
    [this](const TriangleMesh& built) { return buildMeshGizmoModel(built); },
    [this](const std::shared_ptr<vke::Model>& model) {
      const auto white = whiteTexture();
      auto renderObject = white ? m_renderer->getAssetManager()->loadRenderObject(white, white, model) : nullptr;
      if (renderObject)
      {
        // The triangles are one-sided, and the outline should show from either side.
        renderObject->setTwoSided(true);
      }

      return renderObject;
    },
    gizmoReleaser(m_renderer));
}

void GpuAssetCache::dropMeshGizmo(const uuids::uuid& ownerUUID)
{
  m_meshGizmos.drop(ownerUUID, gizmoReleaser(m_renderer));
}

void GpuAssetCache::loadLightGizmoAssets()
{
  if (m_lightGizmoAssetsTried)
  {
    return;
  }

  m_lightGizmoAssetsTried = true;

  try
  {
    m_lightGizmoModel = m_renderer->getAssetManager()->loadModel("assets/models/billboard_quad.glb");
    m_lightGizmoIcon = m_renderer->getAssetManager()->loadTexture("assets/textures/light_gizmo.png", false);
  }
  catch (const std::exception& e)
  {
    m_lightGizmoModel.reset();
    m_lightGizmoIcon.reset();

    Log::error(LogCategory::engine, std::string("Could not load the light sprite assets ") +
      "(assets/models/billboard_quad.glb, assets/textures/light_gizmo.png); lights will have no sprite: " + e.what());
  }
}

std::shared_ptr<vke::RenderObject> GpuAssetCache::getLightGizmo(const uuids::uuid& ownerUUID)
{
  if (const auto it = m_lightGizmos.find(ownerUUID); it != m_lightGizmos.end())
  {
    return it->second;
  }

  loadLightGizmoAssets();

  if (!m_lightGizmoModel || !m_lightGizmoIcon)
  {
    return nullptr;
  }

  auto renderObject = m_renderer->getAssetManager()->loadRenderObject(m_lightGizmoIcon, m_lightGizmoIcon,
                                                                      m_lightGizmoModel);

  m_lightGizmos[ownerUUID] = renderObject;

  return renderObject;
}

static_assert(maxTerrainPaletteMaterials == vke::s_maxVolumeMaterials);

namespace {
  vke::VolumeRegion toRegion(const terrain::SampleBox& box)
  {
    return { box.min, box.max };
  }
}

void GpuAssetCache::releaseTerrainSurfaces(CachedTerrainSurface& cached)
{
  const auto assetManager = m_renderer->getAssetManager();

  if (cached.current)
  {
    assetManager->release(std::move(cached.current));
  }

  if (cached.replacement)
  {
    assetManager->release(std::move(cached.replacement));
  }
}

void GpuAssetCache::createTerrainSurface(const uuids::uuid& terrainUUID, CachedTerrainSurface& cached,
                                         const terrain::SampleBox& bounds, const bool asReplacement)
{
  try
  {
    auto surface = m_renderer->getAssetManager()->createVolumeSurface(
      { .cellSize = cached.voxelSize, .chunkCells = terrain::surfaceChunkCells },
      TerrainVolumeSource::forSurface(cached.feed, bounds, cached.openSides));

    if (asReplacement)
    {
      cached.replacement = std::move(surface);
      cached.replacementBounds = bounds;
      cached.replacementPalette.reset();
    }
    else
    {
      cached.current = std::move(surface);
      cached.currentBounds = bounds;
      cached.currentPalette.reset();
    }

    cached.failedFor.reset();
  }
  catch (const std::exception& e)
  {
    cached.failedFor = bounds;

    Log::warn(LogCategory::engine, "Could not create the surface for terrain " + uuids::to_string(terrainUUID) +
      ": " + e.what());
  }
}

bool GpuAssetCache::loadPaletteTextures(const std::span<const terrain::TerrainMaterial> palette)
{
  for (const auto& material : palette.first(std::min(palette.size(), maxTerrainPaletteMaterials)))
  {
    for (const auto& uuid : { material.albedoTexture, material.specularTexture })
    {
      if (uuid.is_nil())
      {
        continue;
      }

      if (m_budget.spent())
      {
        return false;
      }

      static_cast<void>(getTexture(uuid));
    }
  }

  return true;
}

void GpuAssetCache::applyTerrainPalette(const uuids::uuid& terrainUUID, CachedTerrainSurface& cached,
                                        const std::span<const terrain::TerrainMaterial> palette)
{
  if (!cached.current && !cached.replacement)
  {
    return;
  }

  if (palette.size() > maxTerrainPaletteMaterials && !cached.loggedPaletteTruncated)
  {
    cached.loggedPaletteTruncated = true;

    Log::warn(LogCategory::assets, "Terrain " + uuids::to_string(terrainUUID) + " has " +
      std::to_string(palette.size()) + " palette materials; only the first " +
      std::to_string(maxTerrainPaletteMaterials) + " are drawn");
  }

  if (cached.paletteInput.inputChanged(palette))
  {
    cached.loggedPaletteFailure = false;
  }

  if (cached.paletteInput.needsResolve(palette))
  {
    // The surfaces keep the palette they have until every texture is loaded.
    if (!loadPaletteTextures(palette))
    {
      m_loadsDeferred = true;
      return;
    }

    bool usedPlaceholder = false;

    cached.resolvedPalette = resolveTerrainPalette<vke::Texture2D>(
      palette, [this](const uuids::uuid& uuid) { return getTexture(uuid); },
      [this] {
        return m_gizmoTextures.get("assets/textures/missing_texture.png", [this] {
          return m_renderer->getAssetManager()->loadTexture("assets/textures/missing_texture.png");
        });
      },
      [this, &usedPlaceholder](const uuids::uuid& uuid) {
        usedPlaceholder = true;
        m_missingAssets.report(uuids::to_string(uuid), describeAsset(uuid, AssetType::Texture));
      });

    cached.paletteInput.record(palette, usedPlaceholder);
  }

  const auto& resolved = cached.resolvedPalette;

  const auto applyTo = [&](const std::shared_ptr<vke::VolumeSurface>& surface,
                           TerrainPaletteApplication<vke::Texture2D>& applied) {
    if (!surface || !applied.needsApply(resolved))
    {
      return;
    }

    // setPalette throws and changes nothing, so recording first keeps a rejected palette from being retried (and
    // its texture arrays rebuilt) every frame.
    applied.markApplied(resolved);

    std::vector<vke::VolumeMaterial> materials;
    materials.reserve(resolved.size());
    for (const auto& entry : resolved)
    {
      materials.push_back({ .albedo = entry.albedo, .color = entry.color, .specular = entry.specular,
                            .textureScale = entry.textureScale });
    }

    try
    {
      m_budget.run([&surface, &materials] { surface->setPalette(materials); });
    }
    catch (const std::exception& e)
    {
      if (!cached.loggedPaletteFailure)
      {
        cached.loggedPaletteFailure = true;

        Log::warn(LogCategory::assets, "Could not apply the palette of terrain " + uuids::to_string(terrainUUID) +
          ": " + e.what());
      }
    }
  };

  applyTo(cached.current, cached.currentPalette);
  applyTo(cached.replacement, cached.replacementPalette);
}

std::shared_ptr<vke::VolumeSurface> GpuAssetCache::getTerrainSurface(
  const uuids::uuid& terrainUUID, const std::shared_ptr<const terrain::TerrainVolume>& volume, const uint8_t openSides,
  const std::span<const terrain::TerrainMaterial> palette)
{
  if (!volume)
  {
    return nullptr;
  }

  auto it = m_terrainSurfaces.find(terrainUUID);

  if (it != m_terrainSurfaces.end() &&
      (it->second.voxelSize != volume->voxelSize() || it->second.openSides != openSides))
  {
    releaseTerrainSurfaces(it->second);
    m_terrainSurfaces.erase(it);
    it = m_terrainSurfaces.end();
  }

  if (it == m_terrainSurfaces.end())
  {
    CachedTerrainSurface fresh;
    fresh.snapshot = std::make_shared<const terrain::TerrainVolume::ChunkMap>(volume->snapshotChunks());
    fresh.feed = std::make_shared<TerrainSurfaceFeed>(fresh.snapshot);
    fresh.voxelSize = volume->voxelSize();
    fresh.openSides = openSides;
    fresh.revision = volume->revision();
    fresh.desired = terrain::desiredSurfaceBounds(volume->occupiedBounds(), openSides);

    it = m_terrainSurfaces.emplace(terrainUUID, std::move(fresh)).first;
  }

  auto& cached = it->second;

  if (cached.revision != volume->revision())
  {
    auto next = std::make_shared<const terrain::TerrainVolume::ChunkMap>(volume->snapshotChunks());
    const auto changed = terrain::changedChunks(*cached.snapshot, *next);
    const terrain::SampleBox region = terrain::chunkSampleBounds(changed);

    cached.feed->publish(next, [&] {
      if (region.empty())
      {
        return;
      }

      if (cached.current)
      {
        cached.current->invalidate(toRegion(region));
      }

      if (cached.replacement)
      {
        cached.replacement->invalidate(toRegion(region));
      }
    });

    cached.snapshot = std::move(next);
    cached.revision = volume->revision();

    const terrain::SampleBox desired = terrain::desiredSurfaceBounds(volume->occupiedBounds(), openSides);

    if (!terrain::sameBox(desired, cached.desired))
    {
      cached.desired = desired;
      cached.failedFor.reset();
      cached.loggedTooLarge = false;
    }
  }

  if (cached.failedFor && terrain::sameBox(*cached.failedFor, cached.desired))
  {
    applyTerrainPalette(terrainUUID, cached, palette);

    return cached.current;
  }

  terrain::SurfaceSlots slots;

  if (cached.current)
  {
    slots.current = cached.currentBounds;
  }

  if (cached.replacement)
  {
    slots.replacement = cached.replacementBounds;
    slots.replacementPending = cached.replacement->pendingFraction();
  }

  if (cached.current)
  {
    slots.currentPending = cached.current->pendingFraction();
  }

  const terrain::SurfacePlan plan = terrain::planTerrainSurface(cached.desired, slots, openSides != 0);

  switch (plan.step)
  {
    case terrain::SurfaceStep::createCurrent:
      createTerrainSurface(terrainUUID, cached, plan.bounds, false);
      break;
    case terrain::SurfaceStep::createReplacement:
      createTerrainSurface(terrainUUID, cached, plan.bounds, true);
      break;
    case terrain::SurfaceStep::promote:
      if (cached.current)
      {
        m_renderer->getAssetManager()->release(std::move(cached.current));
      }

      cached.current = std::move(cached.replacement);
      cached.currentBounds = cached.replacementBounds;
      cached.currentPalette = std::move(cached.replacementPalette);
      cached.replacementPalette.reset();
      cached.replacement.reset();
      break;
    case terrain::SurfaceStep::tooLarge:
      if (!cached.loggedTooLarge)
      {
        cached.loggedTooLarge = true;

        Log::warn(LogCategory::engine, "Terrain " + uuids::to_string(terrainUUID) + " needs " +
          std::to_string(terrain::surfaceChunkCount(plan.bounds)) + " surface chunks (more than " +
          std::to_string(terrain::maxSurfaceChunks) + "), so its surface is not drawn or grown");
      }
      break;
    case terrain::SurfaceStep::keep:
      break;
  }

  applyTerrainPalette(terrainUUID, cached, palette);

  return cached.current;
}

terrain::TerrainSurfaceStatus GpuAssetCache::terrainSurfaceStatus(const uuids::uuid& terrainUUID) const
{
  terrain::TerrainSurfaceStatus status;

  const auto it = m_terrainSurfaces.find(terrainUUID);
  if (it == m_terrainSurfaces.end())
  {
    return status;
  }

  const CachedTerrainSurface& cached = it->second;
  status.hasSurface = cached.current != nullptr;
  status.tooLarge = cached.loggedTooLarge;
  status.growing = cached.replacement != nullptr;

  if (cached.replacement)
  {
    status.pending = cached.replacement->pendingFraction();
  }
  else if (cached.current)
  {
    status.pending = cached.current->pendingFraction();
  }

  return status;
}

float GpuAssetCache::terrainPendingNear(const uuids::uuid& terrainUUID, const terrain::SampleBox& held,
                                        const glm::vec3 localPoint, const float radius) const
{
  const auto it = m_terrainSurfaces.find(terrainUUID);
  if (it == m_terrainSurfaces.end())
  {
    return 1.0f;
  }

  const CachedTerrainSurface& cached = it->second;
  const bool stuck = cached.loggedTooLarge || cached.failedFor.has_value();

  if (!cached.current)
  {
    return stuck ? 0.0f : 1.0f;
  }

  if (!stuck && !terrain::surfaceHolds(cached.currentBounds, cached.desired, held))
  {
    return 1.0f;
  }

  return cached.current->pendingFraction(localPoint, radius);
}

void GpuAssetCache::trimTerrainSurfaces(const std::unordered_set<uuids::uuid>& drawnTerrains)
{
  for (auto it = m_terrainSurfaces.begin(); it != m_terrainSurfaces.end();)
  {
    if (drawnTerrains.contains(it->first))
    {
      ++it;
      continue;
    }

    releaseTerrainSurfaces(it->second);
    it = m_terrainSurfaces.erase(it);
  }
}

void GpuAssetCache::applyPendingReset()
{
  if (!m_resetPending)
  {
    return;
  }

  m_resetPending = false;
  ++m_resetCount;

  const auto assetManager = m_renderer->getAssetManager();

  for (auto& entry : m_renderObjects)
  {
    releaseObject(entry.second);
  }
  m_lastFound = nullptr;
  m_renderObjects.clear();

  for (auto& entry : m_terrainSurfaces)
  {
    releaseTerrainSurfaces(entry.second);
  }
  m_terrainSurfaces.clear();

  m_missingAssets.clear();

  m_modelReads.cancel();
  m_requestedModels.clear();

  m_models.drain([&assetManager](std::shared_ptr<vke::Model> model) { assetManager->release(std::move(model)); });
  m_textures.drain([&assetManager](std::shared_ptr<vke::Texture2D> texture) {
    assetManager->release(std::move(texture));
  });
  m_rigs.clear();
}

std::uint64_t GpuAssetCache::getResetCount() const
{
  return m_resetCount;
}

void GpuAssetCache::pruneStale(const std::unordered_set<uuids::uuid>& liveUUIDs)
{
  m_lastFound = nullptr;
  // Dropped, not released: a pruned uuid is not in the gathered scene, so no batch still borrows its render object.
  std::erase_if(m_renderObjects, [&liveUUIDs](const auto& entry) { return !liveUUIDs.contains(entry.first); });
  std::erase_if(m_colliderGizmos, [&liveUUIDs](const auto& entry) { return !liveUUIDs.contains(entry.first); });
  for (auto it = m_hullGizmos.begin(); it != m_hullGizmos.end();)
  {
    if (liveUUIDs.contains(it->first))
    {
      ++it;
      continue;
    }

    releaseHullGizmo(it->second);
    it = m_hullGizmos.erase(it);
  }

  m_meshGizmos.keepOnly(liveUUIDs, gizmoReleaser(m_renderer));

  std::erase_if(m_lightGizmos, [&liveUUIDs](const auto& entry) { return !liveUUIDs.contains(entry.first); });
}
