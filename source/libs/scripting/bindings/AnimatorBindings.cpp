#include "AnimatorBindings.h"
#include "BindingContext.h"
#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Animator.h>
#include <objects/components/Component.h>
#include <objects/components/ModelRenderer.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <uuid.h>

namespace {
  // Smaller changes are not worth a message: a script may set these every tick.
  constexpr float minSpeedChange = 0.02f;
  constexpr float minPhaseChange = 1.0f / 500.0f;

  // The managed caller marshals the string to a C# string before its next call.
  thread_local std::string s_returnBuffer;

  std::shared_ptr<Object> objectOf(const char* uuid)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(uuid);

    return parsed ? objectManager->getObjectByUUID(*parsed) : nullptr;
  }

  std::shared_ptr<Animator> componentOf(const std::shared_ptr<Object>& object)
  {
    return object ? object->getComponent<Animator>(ComponentType::animator) : nullptr;
  }

  // False in a stopped scene and its preview, where a call must leave the authored scene alone for Play.
  bool sceneStarted()
  {
    const auto objectManager = BindingContext::getObjectManager();

    return objectManager && objectManager->isStarted();
  }

  // The object's Animator, started so that a call ahead of its first tick neither loses a change nor reads blanks.
  std::shared_ptr<Animator> started(const std::shared_ptr<Object>& object)
  {
    const auto animator = componentOf(object);
    if (animator && sceneStarted() && animator->startIfNeeded(BindingContext::getTick()))
    {
      BindingContext::recordComponentEdit(object->getUUID(), animator);
    }

    return animator;
  }

  // What the getters answer from: in an unstarted scene, what Play would start with.
  AnimationState stateOf(const Animator& animator)
  {
    return sceneStarted() ? animator.getState() : animator.startState(BindingContext::getTick());
  }

  template <typename Change>
  void changeState(const std::shared_ptr<Object>& object, const Change& change)
  {
    const auto animator = sceneStarted() ? started(object) : nullptr;
    if (!animator)
    {
      return;
    }

    const auto before = animator->getState();
    change(*animator);

    if (animator->getState() != before)
    {
      BindingContext::recordComponentEdit(object->getUUID(), animator);
    }
  }

  std::shared_ptr<const AnimationClipAsset> clipOf(const AnimationState& state)
  {
    const auto registry = BindingContext::getAssetRegistry();

    return registry ? registry->animationClip(state.clip) : nullptr;
  }

  float durationOf(const AnimationState& state)
  {
    const auto clip = clipOf(state);

    return clip ? clip->clip.duration : 0.0f;
  }

  float phaseNow(const AnimationState& state)
  {
    return phaseAt(state, static_cast<double>(BindingContext::getTick()), BindingContext::getStepSeconds(),
                   durationOf(state));
  }

  void playOn(const std::shared_ptr<Object>& object, const uuids::uuid& clip, const float blendSeconds,
              const float startPhase)
  {
    changeState(object, [&](Animator& animator)
    {
      const float unset = animator.getState().speed < 0.0f ? 1.0f : 0.0f;
      animator.play(clip, blendSeconds, std::isnan(startPhase) ? unset : startPhase, BindingContext::getTick());
    });
  }

  bool play(const char* uuid, const char* clipName, const float blendSeconds, const float startPhase)
  {
    const auto object = objectOf(uuid);
    const auto registry = BindingContext::getAssetRegistry();
    if (!sceneStarted() || !componentOf(object) || !registry || !clipName)
    {
      return false;
    }

    const auto model = object->getComponent<ModelRenderer>(ComponentType::modelRenderer);
    const auto skeleton = model ? skeletonForModel(*registry, model->getModelUUID()) : std::nullopt;
    const auto clip = skeleton ? clipNamed(*registry, *skeleton, clipName) : std::nullopt;
    if (!clip)
    {
      return false;
    }

    playOn(object, *clip, blendSeconds, startPhase);

    return true;
  }

  bool playClip(const char* uuid, const char* clipUuid, const float blendSeconds, const float startPhase)
  {
    const auto object = objectOf(uuid);
    const auto registry = BindingContext::getAssetRegistry();
    if (!sceneStarted() || !componentOf(object) || !registry || !clipUuid)
    {
      return false;
    }

    const auto clip = uuids::uuid::from_string(clipUuid);
    if (!clip || clip->is_nil() || !registry->getByUUIDOfType(*clip, AssetType::AnimationClip))
    {
      return false;
    }

    playOn(object, *clip, blendSeconds, startPhase);

    return true;
  }

  void stop(const char* uuid, const float blendSeconds)
  {
    changeState(objectOf(uuid), [blendSeconds](Animator& animator)
    {
      if (!animator.getState().clip.is_nil())
      {
        animator.stop(blendSeconds, BindingContext::getTick());
      }
    });
  }

  void setSpeed(const char* uuid, const float speed)
  {
    if (!std::isfinite(speed))
    {
      return;
    }

    changeState(objectOf(uuid), [speed](Animator& animator)
    {
      const auto state = animator.getState();
      const float target = std::clamp(speed, Animator::minSpeed, Animator::maxSpeed);

      // Crossing, reaching or leaving zero is always more than this share of the current speed.
      if (target == state.speed || std::abs(target - state.speed) < minSpeedChange * std::abs(state.speed))
      {
        animator.requestSpeed(target);
        return;
      }

      animator.setSpeed(target, BindingContext::getTick(), BindingContext::getStepSeconds(), durationOf(state));
    });
  }

  float getSpeed(const char* uuid)
  {
    const auto animator = started(objectOf(uuid));

    return animator ? animator->getRequestedSpeed().value_or(stateOf(*animator).speed) : 0.0f;
  }

  void setPhase(const char* uuid, const float phase, const float seconds)
  {
    if (!std::isfinite(phase))
    {
      return;
    }

    changeState(objectOf(uuid), [phase, seconds](Animator& animator)
    {
      const auto state = animator.getState();
      // A clip at speed 0 rests at its start phase, even while views still glide there, and any other phase counts.
      const bool resting = state.speed == 0.0f;
      float distance = std::abs(std::clamp(phase, 0.0f, 1.0f) - (resting ? state.startPhase : phaseNow(state)));
      if (state.loop)
      {
        distance = std::min(distance, 1.0f - distance);
      }

      if (resting ? distance > 0.0f : distance >= minPhaseChange)
      {
        animator.setPhase(phase, seconds, BindingContext::getTick());
      }
    });
  }

  float getPhase(const char* uuid)
  {
    const auto animator = started(objectOf(uuid));

    // Without a clip a state that does not loop counts as at its end, where the next play must not begin.
    if (!animator)
    {
      return 0.0f;
    }

    const auto state = stateOf(*animator);

    return clipOf(state) ? phaseNow(state) : 0.0f;
  }

  void setLoop(const char* uuid, const bool loop)
  {
    changeState(objectOf(uuid), [loop](Animator& animator)
    {
      const auto state = animator.getState();
      if (state.loop != loop)
      {
        animator.setLoop(loop, BindingContext::getTick(), BindingContext::getStepSeconds(), durationOf(state));
      }
    });
  }

  bool getLoop(const char* uuid)
  {
    const auto animator = started(objectOf(uuid));

    return animator && stateOf(*animator).loop;
  }

  const char* getClipName(const char* uuid)
  {
    const auto animator = started(objectOf(uuid));
    const auto clip = animator ? clipOf(stateOf(*animator)) : nullptr;
    s_returnBuffer = clip ? clip->clip.name : std::string();

    return s_returnBuffer.c_str();
  }

  bool isFinished(const char* uuid)
  {
    const auto animator = sceneStarted() ? started(objectOf(uuid)) : nullptr;
    if (!animator)
    {
      return false;
    }

    const auto state = animator->getState();
    const auto clip = clipOf(state);

    return clip && finishedAt(state, static_cast<double>(BindingContext::getTick()),
                              BindingContext::getStepSeconds(), clip->clip.duration);
  }

  bool has(const char* uuid)
  {
    return componentOf(objectOf(uuid)) != nullptr;
  }
}

AnimatorBindings AnimatorBindingsProvider::getBindings()
{
  return AnimatorBindings {
    .play = &play,
    .playClip = &playClip,
    .stop = &stop,
    .setSpeed = &setSpeed,
    .getSpeed = &getSpeed,
    .setPhase = &setPhase,
    .getPhase = &getPhase,
    .getClipName = &getClipName,
    .isFinished = &isFinished,
    .has = &has,
    .setLoop = &setLoop,
    .getLoop = &getLoop
  };
}
