#include "ParticleBridge.h"
#include "GpuAssetCache.h"
#include "ParticleDescription.h"
#include "RenderComponents.h"
#include <assets/AssetRegistry.h>
#include <objects/ObjectManager.h>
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

  vke::ParticleEmitterDescription describe(const ParticleLayer& layer, GpuAssetCache& assetCache)
  {
    return describeParticleLayer(layer, layer.texture ? assetCache.getTexture(*layer.texture) : nullptr);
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

void ParticleBridge::update(const ObjectManager& objectManager, GpuAssetCache& assetCache,
                            const std::span<const uuids::uuid> highlightUUIDs, const ParticleFrameContext& context)
{
  const auto now = std::chrono::steady_clock::now();
  const float frameDelta = m_lastUpdate
    ? clampParticleFrameDelta(std::chrono::duration<double>(now - *m_lastUpdate).count())
    : 0.0f;
  m_lastUpdate = now;
  ++m_frame;

  const auto* registry = assetCache.getAssetRegistry();

  // A reset released every texture the systems were described with; forgetting the effect re-describes them.
  if (assetCache.getResetCount() != m_seenResetCount)
  {
    m_seenResetCount = assetCache.getResetCount();

    for (auto& entry : m_instances)
    {
      entry.second.effect.reset();
    }
  }

  for (const auto& object : objectManager.getAllObjects())
  {
    const auto components = gatherRenderComponents(*object);

    if (!components.transform || !components.particleEmitter)
    {
      continue;
    }

    const auto uuid = object->getUUID();
    const auto effect = registry->particleEffect(components.particleEmitter->getEffect());

    auto& instance = m_instances[uuid];
    instance.lastSeenFrame = m_frame;

    ParticlePlaybackFrame frame = particlePlaybackFrame(context);
    frame.frameDelta = frameDelta;
    frame.selected = std::ranges::find(highlightUUIDs, uuid) != highlightUUIDs.end();
    frame.effectLoaded = effect != nullptr;
    frame.effectLooping = !effect || !effect->finiteDuration();
    frame.finished = !instance.systems.empty() &&
                     std::ranges::all_of(instance.systems, [](const auto& system) {
                       const auto& description = system->getDescription();
                       return particleLayerFinished(description.looping, description.duration, system->getTime(),
                                                    system->getAliveCount());
                     });

    step(uuid, instance, *components.particleEmitter, *components.transform, effect, assetCache, frame);
  }

  // Dropping the last reference retires a system's buffers once no frame in flight uses them.
  std::erase_if(m_instances, [this](const auto& entry) { return entry.second.lastSeenFrame != m_frame; });
}

std::optional<ParticlePreviewStatus> ParticleBridge::previewStatus(const uuids::uuid& emitter) const
{
  const auto found = m_instances.find(emitter);

  if (found == m_instances.end() || found->second.systems.empty())
  {
    return std::nullopt;
  }

  ParticlePreviewStatus status;

  for (const auto& system : found->second.systems)
  {
    status.elapsed = std::max(status.elapsed, system->getTime());
    status.alive += system->getAliveCount();
  }

  return status;
}

void ParticleBridge::step(const uuids::uuid& uuid, Instance& instance, const ParticleEmitter& emitter,
                          const Transform& transform, const std::shared_ptr<const ParticleEffect>& effect,
                          GpuAssetCache& assetCache, const ParticlePlaybackFrame& frame)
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
    const auto model = objectMatrix(transform);

    for (const auto& system : instance.systems)
    {
      renderer3D->renderParticleSystem(system, model);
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
        assetManager->createParticleSystem(describe(effect->layers[i], assetCache), particleSeed(uuid, i)));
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
      instance.systems[i]->setDescription(describe(effect->layers[i], assetCache));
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
