#include "ParticleBridge.h"
#include "GpuAssetCache.h"
#include "ParticleDescription.h"
#include "RenderLimits.h"
#include "RenderSceneCache.h"
#include <assets/AssetRegistry.h>
#include <objects/components/ParticleEmitter.h>
#include <particles/ParticleEffect.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <Log.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/assets/particleSystems/ParticleSystem.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/renderer3D/Renderer3D.h>
#include <algorithm>
#include <exception>
#include <string>

namespace {
  glm::mat4 objectMatrix(const Transform& transform)
  {
    return glm::translate(glm::mat4(1.0f), transform.getPosition()) * glm::mat4_cast(transform.getOrientation()) *
           glm::scale(glm::mat4(1.0f), transform.getScale());
  }

  vke::ParticleEmitterDescription describe(const ParticleLayer& layer, GpuAssetCache& assetCache, const float amount)
  {
    auto description = describeParticleLayer(layer, layer.texture ? assetCache.getTexture(*layer.texture) : nullptr);
    scaleParticleAmount(description, amount);

    return description;
  }
}

void ParticleBridge::Instance::clear()
{
  systems.clear();
  effect.reset();
}

void ParticleBridge::Instance::setEmitting(const bool emit)
{
  emitting = emit;

  for (const auto& system : systems)
  {
    if (emit)
    {
      system->play();
    }
    else
    {
      system->stop();
    }
  }
}

void ParticleBridge::setLimits(const float amount, const float distance, const glm::vec3& camera)
{
  m_distance = distance;
  m_camera = camera;

  if (const float limited = limitedParticleAmount(amount); limited != m_amount)
  {
    m_amount = limited;
    forgetSceneEffects();
  }
}

void ParticleBridge::update(const RenderSceneCache& renderScene, GpuAssetCache& assetCache,
                            const std::span<const uuids::uuid> highlightUUIDs, const ParticleFrameContext& context,
                            const vke::ViewMask viewMask, const ScenePreviewOverlay* scenePreview,
                            const std::optional<PlayerViewer<vke::ViewMask>>& viewer)
{
  const auto now = std::chrono::steady_clock::now();
  const float frameDelta = m_lastUpdate
    ? clampParticleFrameDelta(std::chrono::duration<double>(now - *m_lastUpdate).count())
    : 0.0f;
  m_lastUpdate = now;
  ++m_frame;

  const auto* registry = assetCache.getAssetRegistry();

  applyAssetChanges(assetCache);

  // Dropping the playback state too makes the instances start as if just loaded once particles are allowed again.
  if (dropsEveryParticle(m_amount))
  {
    m_instances.clear();
    return;
  }

  RenderComponents previewStorage;

  for (const auto index : renderScene.particleEmitters())
  {
    const auto& entry = renderScene.entries()[index];
    const auto* object = entry.object;
    const auto& components = RenderSceneCache::previewed(entry, scenePreview, previewStorage);

    if (!components.transform || !components.particleEmitter)
    {
      continue;
    }

    const auto uuid = object->getUUID();
    const auto effect = registry->particleEffect(components.particleEmitter->getEffect());

    auto& instance = m_instances[uuid];
    instance.lastSeenFrame = m_frame;
    instance.amount = m_amount;

    ParticlePlaybackFrame frame = particlePlaybackFrame(
      context, uuid, std::ranges::find(highlightUUIDs, uuid) != highlightUUIDs.end());
    frame.frameDelta = frameDelta;
    frame.effectLoaded = effect != nullptr;
    frame.effectLooping = !effect || !effect->finiteDuration();
    frame.finished = instanceFinished(instance);

    const bool distant = beyondParticleDistance(components.transform->getPosition(), m_camera, m_distance);
    const ParticleDistanceCull cull = cullByParticleDistance(distant, frame.effectLooping);
    frame.frozen = cull.frozen;

    // An emitter this viewer does not see is still submitted, in no view, so its effect keeps time.
    const auto views = drawnViews(components.particleEmitter->getVisibility(), *object, viewer, viewMask)
                         .value_or(vke::ViewMask::none());

    step(uuid, instance, *components.particleEmitter, objectMatrix(*components.transform), effect, assetCache, frame,
         cull.hidden ? vke::ViewMask::none() : views);
  }

  // Dropping the last reference retires a system's buffers once no frame in flight uses them.
  std::erase_if(m_instances, [this](const auto& entry) { return entry.second.lastSeenFrame != m_frame; });
}

void ParticleBridge::updateIsolated(const std::optional<uuids::uuid>& effect, GpuAssetCache& assetCache,
                                    const ParticlePreviewOverride& preview, const vke::ViewMask viewMask)
{
  const auto now = std::chrono::steady_clock::now();
  const float frameDelta = m_isolatedLastUpdate
    ? clampParticleFrameDelta(std::chrono::duration<double>(now - *m_isolatedLastUpdate).count())
    : 0.0f;
  m_isolatedLastUpdate = now;

  applyAssetChanges(assetCache);

  const uuids::uuid key = effect.value_or(uuids::uuid{});
  const auto body = effect ? assetCache.getAssetRegistry()->particleEffect(key) : nullptr;

  m_isolatedEmitter.setEffect(key);

  ParticlePlaybackFrame frame = isolatedParticlePlaybackFrame(preview);
  frame.frameDelta = frameDelta;
  frame.effectLoaded = body != nullptr;
  frame.effectLooping = !body || !body->finiteDuration();
  frame.finished = instanceFinished(m_isolated);

  step(key, m_isolated, m_isolatedEmitter, glm::mat4(1.0f), body, assetCache, frame, viewMask);
}

std::optional<ParticlePreviewStatus> ParticleBridge::previewStatus(const uuids::uuid& emitter) const
{
  const auto found = m_instances.find(emitter);

  return found == m_instances.end() ? std::nullopt : statusOf(found->second);
}

std::optional<ParticlePreviewStatus> ParticleBridge::isolatedStatus() const
{
  return statusOf(m_isolated);
}

std::optional<ParticlePreviewStatus> ParticleBridge::statusOf(const Instance& instance)
{
  if (instance.systems.empty())
  {
    return std::nullopt;
  }

  ParticlePreviewStatus status;

  for (const auto& system : instance.systems)
  {
    status.elapsed = std::max(status.elapsed, system->getTime());
    status.alive += system->getAliveCount();
  }

  return status;
}

bool ParticleBridge::instanceFinished(const Instance& instance)
{
  return !instance.systems.empty() &&
         std::ranges::all_of(instance.systems, [](const auto& system) {
           const auto& description = system->getDescription();
           return particleLayerFinished(description.looping, description.duration, system->getTime(),
                                        system->getAliveCount());
         });
}

void ParticleBridge::applyAssetChanges(const GpuAssetCache& assetCache)
{
  const auto registryVersion = assetCache.getAssetRegistry()->getVersion();
  if (assetCache.getResetCount() == m_seenResetCount && registryVersion == m_seenRegistryVersion)
  {
    return;
  }

  m_seenResetCount = assetCache.getResetCount();
  m_seenRegistryVersion = registryVersion;
  m_isolated.effect.reset();
  forgetSceneEffects();
}

void ParticleBridge::forgetSceneEffects()
{
  for (auto& entry : m_instances)
  {
    entry.second.effect.reset();
  }
}

void ParticleBridge::step(const uuids::uuid& uuid, Instance& instance, const ParticleEmitter& emitter,
                          const glm::mat4& model, const std::shared_ptr<const ParticleEffect>& effect,
                          GpuAssetCache& assetCache, const ParticlePlaybackFrame& frame, const vke::ViewMask viewMask)
{
  const auto actions = instance.playback.step(emitter, frame);

  if (actions.destroy)
  {
    instance.clear();
  }

  if (actions.create)
  {
    build(uuid, instance, effect, assetCache);
  }
  else if (effect && instance.playback.hasInstance() && instance.effect != effect)
  {
    refresh(uuid, instance, effect, assetCache);
  }

  if (actions.restart)
  {
    for (const auto& system : instance.systems)
    {
      system->restart();
    }
  }

  if (actions.setEmitting)
  {
    instance.setEmitting(*actions.setEmitting);
  }

  for (const auto& system : instance.systems)
  {
    system->advance(actions.advance);
  }

  if (actions.draw)
  {
    const auto renderer3D = assetCache.getRenderer()->getRenderingManager()->getRenderer3D();
    for (const auto& system : instance.systems)
    {
      renderer3D->renderParticleSystem(system, model, viewMask);
    }
  }
}

void ParticleBridge::build(const uuids::uuid& uuid, Instance& instance,
                           const std::shared_ptr<const ParticleEffect>& effect, GpuAssetCache& assetCache)
{
  instance.clear();
  instance.effect = effect;

  try
  {
    const auto assetManager = assetCache.getRenderer()->getAssetManager();

    for (std::size_t i = 0; i < effect->layers.size(); ++i)
    {
      instance.systems.push_back(
        assetManager->createParticleSystem(describe(effect->layers[i], assetCache, instance.amount),
                                           particleSeed(uuid, i)));
    }
  }
  catch (const std::exception& e)
  {
    instance.systems.clear();
    reportFailure(uuid, instance, effect, e.what());
  }
}

void ParticleBridge::refresh(const uuids::uuid& uuid, Instance& instance,
                             const std::shared_ptr<const ParticleEffect>& effect, GpuAssetCache& assetCache)
{
  if (instance.systems.empty() || instance.systems.size() != effect->layers.size())
  {
    build(uuid, instance, effect, assetCache);
    instance.setEmitting(instance.emitting);
    return;
  }

  instance.effect = effect;

  try
  {
    for (std::size_t i = 0; i < instance.systems.size(); ++i)
    {
      instance.systems[i]->setDescription(describe(effect->layers[i], assetCache, instance.amount));
    }
  }
  catch (const std::exception& e)
  {
    instance.systems.clear();
    reportFailure(uuid, instance, effect, e.what());
  }
}

void ParticleBridge::reportFailure(const uuids::uuid& uuid, Instance& instance,
                                   const std::shared_ptr<const ParticleEffect>& effect, const char* what)
{
  if (instance.reportedFailure == effect)
  {
    return;
  }

  instance.reportedFailure = effect;
  Log::warn(LogCategory::engine, "Could not create the particle effect of object " + uuids::to_string(uuid) + ": " +
                                   what);
}
