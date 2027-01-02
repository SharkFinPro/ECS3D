#include "AnimationSystem.h"
#include <animation/AnimationPlayback.h>
#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/ObjectOrder.h>
#include <objects/components/Animator.h>
#include <objects/components/Component.h>
#include <cmath>

namespace {
  template<typename Visit>
  void forEachAnimator(const ObjectManager& objectManager, Visit&& visit)
  {
    for (auto* listed : objectsInListOrder(objectManager, ComponentType::animator))
    {
      const auto object = listed->shared_from_this();
      const auto animator = object->getComponent<Animator>(ComponentType::animator);
      if (animator && !objectManager.isMarkedForDeletion(object))
      {
        visit(object->getUUID(), animator);
      }
    }
  }

  // clip is null for one that is not registered, which only a fade or a glide can animate.
  bool isAnimating(const AnimationState& state, const AnimationClipAsset* clip, const uint64_t tick,
                   const float tickSeconds)
  {
    const auto now = static_cast<double>(tick);
    const double elapsed = (now - static_cast<double>(state.startTick)) * tickSeconds;
    if (elapsed < state.blendSeconds)
    {
      return true;
    }

    return clip && state.speed != 0.0f && !finishedAt(state, now, tickSeconds, clip->clip.duration);
  }
}

AnimationSystem::Changed AnimationSystem::start(const ObjectManager& objectManager, const uint64_t tick)
{
  Changed started;
  forEachAnimator(objectManager, [&](const uuids::uuid& uuid, const std::shared_ptr<Animator>& animator)
  {
    if (animator->startIfNeeded(tick))
    {
      started.emplace_back(uuid, animator);
    }
  });

  return started;
}

void AnimationSystem::startSpawned(const std::vector<std::shared_ptr<Object>>& spawned, const uint64_t tick)
{
  for (const auto& object : spawned)
  {
    if (const auto animator = object->findComponent<Animator>(ComponentType::animator))
    {
      static_cast<void>(animator->startIfNeeded(tick));
    }

    startSpawned(object->getChildren(), tick);
  }
}

AnimationSystem::Changed AnimationSystem::fixedUpdate(const ObjectManager& objectManager,
                                                      const AssetRegistry& assetRegistry, const uint64_t tick,
                                                      const float tickSeconds)
{
  Changed started;
  m_finished.clear();
  m_clockTailTicks = tickSeconds > 0.0f ? static_cast<uint64_t>(std::llround(clockTailSeconds / tickSeconds)) : 0;

  forEachAnimator(objectManager, [&](const uuids::uuid& uuid, const std::shared_ptr<Animator>& animator)
  {
    if (animator->startIfNeeded(tick))
    {
      started.emplace_back(uuid, animator);
    }

    const auto state = animator->getState();
    const auto clip = assetRegistry.animationClip(state.clip);
    if (clip && animator->takeFinished(tick, tickSeconds, clip->clip.duration))
    {
      m_finished.push_back({ uuid, clip->clip.name });
    }

    if (isAnimating(state, clip.get(), tick, tickSeconds))
    {
      m_animatedAt = tick;
    }
  });

  return started;
}

bool AnimationSystem::needsClock(const uint64_t tick) const
{
  return m_animatedAt && tick <= *m_animatedAt + m_clockTailTicks;
}

void AnimationSystem::pause(const uint64_t tick)
{
  if (!m_pausedAt)
  {
    m_pausedAt = tick;
  }
}

AnimationSystem::Changed AnimationSystem::resume(const ObjectManager& objectManager, const uint64_t tick)
{
  Changed resumed;
  if (!m_pausedAt)
  {
    return resumed;
  }

  forEachAnimator(objectManager, [&](const uuids::uuid& uuid, const std::shared_ptr<Animator>& animator)
  {
    if (animator->resume(*m_pausedAt, tick))
    {
      resumed.emplace_back(uuid, animator);
    }
  });

  m_pausedAt.reset();

  return resumed;
}

void AnimationSystem::reset()
{
  m_finished.clear();
  m_pausedAt.reset();
  m_animatedAt.reset();
}
