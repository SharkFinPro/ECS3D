#include "ParticleLifetimeSystem.h"
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/ObjectOrder.h>
#include <objects/components/Component.h>
#include <objects/components/ParticleEmitter.h>
#include <particles/ParticleEffect.h>
#include <cmath>
#include <memory>
#include <optional>
#include <unordered_set>

std::vector<uuids::uuid> ParticleLifetimeSystem::fixedUpdate(ObjectManager& objectManager,
                                                             const AssetRegistry& assetRegistry, const float dt)
{
  std::vector<uuids::uuid> destroyed;
  std::unordered_set<uuids::uuid> seen;
  const bool validDt = std::isfinite(dt) && dt > 0.0f;

  // In list order, which is the order finished effects are queued for removal and reported.
  for (auto* listed : objectsInListOrder(objectManager, ComponentType::particleEmitter))
  {
    const auto object = listed->shared_from_this();
    const auto emitter = object->findComponent<ParticleEmitter>(ComponentType::particleEmitter);
    if (!emitter || objectManager.isMarkedForDeletion(object))
    {
      continue;
    }

    const auto uuid = object->getUUID();
    seen.insert(uuid);

    const bool playing = emitter->getPlaying();
    const auto restartSequence = emitter->getRestartSequence();
    const auto effect = emitter->getEffect();

    const auto [it, firstSighting] = m_clocks.try_emplace(uuid);
    auto& clock = it->second;

    if (firstSighting)
    {
      clock.started = playing;
    }
    else if (restartSequence != clock.restartSequence || effect != clock.effect || (playing && !clock.playing))
    {
      clock.elapsed = 0.0f;
      clock.started = playing;
    }

    clock.playing = playing;
    clock.restartSequence = restartSequence;
    clock.effect = effect;

    if (clock.started && validDt)
    {
      clock.elapsed += dt * emitter->getSpeed();
    }

    if (!emitter->getDestroyWhenFinished() || !clock.started)
    {
      continue;
    }

    const auto effectData = assetRegistry.particleEffect(effect);
    if (!effectData)
    {
      continue;
    }

    const auto duration = effectData->finiteDuration();
    if (duration.has_value() && clock.elapsed >= *duration + finishGraceSeconds && objectManager.removeObject(object))
    {
      destroyed.push_back(uuid);
    }
  }

  std::erase_if(m_clocks, [&seen](const auto& entry) { return !seen.contains(entry.first); });

  return destroyed;
}

void ParticleLifetimeSystem::reset()
{
  m_clocks.clear();
}
