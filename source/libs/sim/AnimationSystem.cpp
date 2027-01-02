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
#include <utility>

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

AnimationSystem::Changed AnimationSystem::fixedUpdate(const ObjectManager& objectManager,
                                                      const AssetRegistry& assetRegistry, const uint64_t tick,
                                                      const float tickSeconds)
{
  Changed started;
  m_finished.clear();
  m_clockTailTicks = tickSeconds > 0.0f ? static_cast<uint64_t>(std::llround(clockTailSeconds / tickSeconds)) : 0;

  // A state set since the last step is new, and a view shows it only once the clock reached its start.
  const uint64_t newSince = std::exchange(m_steppedAt, tick).value_or(tick);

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
      m_finished.push_back({ uuid, clip->clip.name, state.sequence, animator });
    }

    if (state.startTick >= newSince || isAnimating(state, clip.get(), tick, tickSeconds))
    {
      m_animatedAt = tick;
    }
  });

  return started;
}

bool AnimationSystem::stillFinished(const ObjectManager& objectManager, const FinishedAnimation& finished)
{
  const auto object = objectManager.getObjectByUUID(finished.object);
  if (!object || objectManager.isMarkedForDeletion(object))
  {
    return false;
  }

  const auto animator = object->getComponent<Animator>(ComponentType::animator);

  return animator && animator == finished.animator.lock() && animator->getState().sequence == finished.sequence;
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
  m_steppedAt.reset();
}
