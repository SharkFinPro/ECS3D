#include "ParticleEmitterBindings.h"
#include "BindingContext.h"
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/ParticleEmitter.h>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

namespace {
  // Scripts run synchronously on the server loop thread and the managed caller marshals the string to a C#
  // string before its next call, so one buffer per thread is enough.
  thread_local std::string s_returnBuffer;

  const char* store(std::string value)
  {
    s_returnBuffer = std::move(value);
    return s_returnBuffer.c_str();
  }

  // Also hands back the parsed object uuid, so a setter that records a replicated edit doesn't have to
  // re-parse the string it just resolved.
  std::shared_ptr<ParticleEmitter> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    if (!parsed.has_value())
    {
      return nullptr;
    }

    const auto object = objectManager->getObjectByUUID(parsed.value());
    if (!object)
    {
      return nullptr;
    }

    const auto emitter = object->getComponent<ParticleEmitter>(ComponentType::particleEmitter);
    if (emitter && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return emitter;
  }

  // Every replicated field, so a setter with a side effect on another field (setPlayOnStart also sets playing
  // while stopped) still counts as a change. The exact compare detects whether a setter wrote at all.
  auto snapshot(const ParticleEmitter& emitter)
  {
    return std::make_tuple(emitter.getEffect(), emitter.getPlayOnStart(), emitter.getPlaying(),
                           emitter.getRestartSequence(), emitter.getSpeed(), emitter.getDestroyWhenFinished(),
                           emitter.getVisibility());
  }

  template <typename Apply>
  void applyAndRecordIfChanged(const uuids::uuid& objectUUID, const std::shared_ptr<ParticleEmitter>& emitter,
                               Apply apply)
  {
    const auto before = snapshot(*emitter);
    apply();

    if (before != snapshot(*emitter))
    {
      BindingContext::recordComponentEdit(objectUUID, emitter);
    }
  }
}

ParticleEmitterBindings ParticleEmitterBindingsProvider::getBindings()
{
  return ParticleEmitterBindings {
    .getEffectUUID = &bindGetEffectUUID,
    .setEffectUUID = &bindSetEffectUUID,
    .getPlaying = &bindGetPlaying,
    .setPlaying = &bindSetPlaying,
    .restart = &bindRestart,
    .getRestartSequence = &bindGetRestartSequence,
    .getSpeed = &bindGetSpeed,
    .setSpeed = &bindSetSpeed,
    .getPlayOnStart = &bindGetPlayOnStart,
    .setPlayOnStart = &bindSetPlayOnStart,
    .getDestroyWhenFinished = &bindGetDestroyWhenFinished,
    .setDestroyWhenFinished = &bindSetDestroyWhenFinished,
    .has = &bindHas,
    .getHiddenFromOwnCamera = &bindGetHiddenFromOwnCamera,
    .setHiddenFromOwnCamera = &bindSetHiddenFromOwnCamera,
    .getVisibleToPlayers = &bindGetVisibleToPlayers,
    .setVisibleToPlayers = &bindSetVisibleToPlayers
  };
}

const char* ParticleEmitterBindingsProvider::bindGetEffectUUID(const char* uuid)
{
  const auto emitter = find(uuid);
  if (!emitter)
  {
    return store("");
  }

  const auto effect = emitter->getEffect();
  return store(effect.is_nil() ? "" : uuids::to_string(effect));
}

bool ParticleEmitterBindingsProvider::bindSetEffectUUID(const char* uuid, const char* effectUUID)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter || !effectUUID)
  {
    return false;
  }

  const std::string text(effectUUID);
  uuids::uuid effect;

  if (!text.empty())
  {
    const auto parsed = uuids::uuid::from_string(text);
    if (!parsed.has_value())
    {
      return false;
    }

    // A nil uuid clears the effect like an empty string; anything else has to be a registered effect.
    if (!parsed->is_nil())
    {
      const auto assetRegistry = BindingContext::getAssetRegistry();
      if (!assetRegistry || !assetRegistry->getByUUIDOfType(*parsed, AssetType::ParticleEffect))
      {
        return false;
      }

      effect = *parsed;
    }
  }

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->setEffect(effect); });

  return true;
}

bool ParticleEmitterBindingsProvider::bindGetPlaying(const char* uuid)
{
  const auto emitter = find(uuid);
  return emitter && emitter->getPlaying();
}

void ParticleEmitterBindingsProvider::bindSetPlaying(const char* uuid, const bool playing)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->setPlaying(playing); });
}

void ParticleEmitterBindingsProvider::bindRestart(const char* uuid)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->restart(); });
}

uint32_t ParticleEmitterBindingsProvider::bindGetRestartSequence(const char* uuid)
{
  const auto emitter = find(uuid);
  return emitter ? emitter->getRestartSequence() : 0u;
}

float ParticleEmitterBindingsProvider::bindGetSpeed(const char* uuid)
{
  const auto emitter = find(uuid);
  return emitter ? emitter->getSpeed() : 0.0f;
}

void ParticleEmitterBindingsProvider::bindSetSpeed(const char* uuid, const float speed)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->setSpeed(speed); });
}

bool ParticleEmitterBindingsProvider::bindGetPlayOnStart(const char* uuid)
{
  const auto emitter = find(uuid);
  return emitter && emitter->getPlayOnStart();
}

void ParticleEmitterBindingsProvider::bindSetPlayOnStart(const char* uuid, const bool playOnStart)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->setPlayOnStart(playOnStart); });
}

bool ParticleEmitterBindingsProvider::bindGetDestroyWhenFinished(const char* uuid)
{
  const auto emitter = find(uuid);
  return emitter && emitter->getDestroyWhenFinished();
}

void ParticleEmitterBindingsProvider::bindSetDestroyWhenFinished(const char* uuid, const bool destroyWhenFinished)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->setDestroyWhenFinished(destroyWhenFinished); });
}

bool ParticleEmitterBindingsProvider::bindHas(const char* uuid)
{
  return find(uuid) != nullptr;
}

bool ParticleEmitterBindingsProvider::bindGetHiddenFromOwnCamera(const char* uuid)
{
  const auto emitter = find(uuid);

  return emitter && emitter->getVisibility().hiddenFromOwnCamera;
}

uint64_t ParticleEmitterBindingsProvider::bindGetVisibleToPlayers(const char* uuid)
{
  const auto emitter = find(uuid);

  return emitter ? emitter->getVisibility().visibleToPlayers : 0u;
}

void ParticleEmitterBindingsProvider::bindSetHiddenFromOwnCamera(const char* uuid, const bool hidden)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter)
  {
    return;
  }

  auto visibility = emitter->getVisibility();
  visibility.hiddenFromOwnCamera = hidden;

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->setVisibility(visibility); });
}

void ParticleEmitterBindingsProvider::bindSetVisibleToPlayers(const char* uuid, const uint64_t players)
{
  uuids::uuid objectUUID;
  const auto emitter = find(uuid, &objectUUID);
  if (!emitter)
  {
    return;
  }

  auto visibility = emitter->getVisibility();
  visibility.visibleToPlayers = players;

  applyAndRecordIfChanged(objectUUID, emitter, [&] { emitter->setVisibility(visibility); });
}
