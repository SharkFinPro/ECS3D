#include "ParticleEmitter.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>

ParticleEmitter::ParticleEmitter()
  : Component(ComponentType::particleEmitter)
{
  loadVariable(m_effect);
  loadVariable(m_playOnStart);
  loadVariable(m_playing);
  loadVariable(m_restartSequence);
  loadVariable(m_speed);
  loadVariable(m_destroyWhenFinished);
  loadVariable(m_visibility);
}

uuids::uuid ParticleEmitter::getEffect() const
{
  return m_effect.get();
}

void ParticleEmitter::setEffect(const uuids::uuid& effect)
{
  m_effect.set(effect);
}

bool ParticleEmitter::getPlayOnStart() const
{
  return m_playOnStart.get();
}

void ParticleEmitter::setPlayOnStart(const bool playOnStart)
{
  m_playOnStart.set(playOnStart);

  if (!m_playOnStart.isLive())
  {
    m_playing.set(playOnStart);
  }
}

bool ParticleEmitter::getPlaying() const
{
  return m_playing.get();
}

void ParticleEmitter::setPlaying(const bool playing)
{
  m_playing.set(playing);
}

std::uint32_t ParticleEmitter::getRestartSequence() const
{
  return m_restartSequence.get();
}

void ParticleEmitter::setRestartSequence(const std::uint32_t restartSequence)
{
  m_restartSequence.set(restartSequence);
}

void ParticleEmitter::restart()
{
  // Unsigned, so passing the maximum wraps to zero.
  setRestartSequence(getRestartSequence() + 1u);
}

float ParticleEmitter::getSpeed() const
{
  return m_speed.get();
}

void ParticleEmitter::setSpeed(const float speed)
{
  // Before the clamp: nan compares false against both bounds, so std::clamp hands it straight back.
  if (!finiteCheck::isFinite(speed))
  {
    return;
  }

  m_speed.set(std::clamp(speed, minSpeed, maxSpeed));
}

bool ParticleEmitter::getDestroyWhenFinished() const
{
  return m_destroyWhenFinished.get();
}

void ParticleEmitter::setDestroyWhenFinished(const bool destroyWhenFinished)
{
  m_destroyWhenFinished.set(destroyWhenFinished);
}

PlayerVisibility ParticleEmitter::getVisibility() const
{
  return m_visibility.get();
}

void ParticleEmitter::setVisibility(const PlayerVisibility& visibility)
{
  m_visibility.set(visibility);
}

nlohmann::json ParticleEmitter::serialize()
{
  const auto effect = m_effect.getInitialValue();

  nlohmann::json data = {
    { "type", "ParticleEmitter" },
    { "effect", effect.is_nil() ? "" : uuids::to_string(effect) },
    { "playOnStart", m_playOnStart.getInitialValue() },
    { "restartSequence", m_restartSequence.getInitialValue() },
    { "speed", m_speed.getInitialValue() },
    { "destroyWhenFinished", m_destroyWhenFinished.getInitialValue() }
  };
  m_visibility.getInitialValue().toJson(data);

  return data;
}

void ParticleEmitter::loadFromJSON(const nlohmann::json& componentData)
{
  // Everything is parsed before anything is assigned, so a bad field leaves the component as it was. A "playing"
  // key from an older file is ignored: playing is runtime state, so the authored value follows playOnStart.
  constexpr const char* owner = "ParticleEmitter";
  const auto effect = componentField::readUuid(owner, componentData, "effect");
  const auto playOnStart = componentField::readBool(owner, componentData, "playOnStart");
  const auto restartSequence = componentField::readRestartSequence(owner, componentData);
  const auto speed = componentField::readOptionalFloat(*this, componentData, "speed", getSpeed());
  const auto destroyWhenFinished = componentField::readBool(owner, componentData, "destroyWhenFinished");

  setVisibility(PlayerVisibility::fromJson(owner, componentData, getVisibility()));

  if (effect)
  {
    setEffect(*effect);
  }

  if (playOnStart)
  {
    setPlayOnStart(*playOnStart);
  }

  if (restartSequence)
  {
    setRestartSequence(*restartSequence);
  }

  if (speed)
  {
    setSpeed(*speed);
  }

  if (destroyWhenFinished)
  {
    setDestroyWhenFinished(*destroyWhenFinished);
  }
}

void ParticleEmitter::pack(net::Message& message) const
{
  message.write(ComponentType::particleEmitter);

  message.write(m_effect.get());
  message.write(m_playOnStart.get());
  message.write(m_playing.get());
  message.write(m_restartSequence.get());
  message.write(m_speed.get());
  message.write(m_destroyWhenFinished.get());
  m_visibility.get().pack(message);
}

void ParticleEmitter::unpack(net::MessageReader& messageReader)
{
  // A bool reads as any nonzero byte being true, so only the speed can be invalid.
  const auto effect = messageReader.read<uuids::uuid>();
  const auto playOnStart = messageReader.read<bool>();
  const auto playing = messageReader.read<bool>();
  const auto restartSequence = messageReader.read<std::uint32_t>();
  const auto speed = messageReader.read<float>();
  const auto destroyWhenFinished = messageReader.read<bool>();
  const auto visibility = PlayerVisibility::unpack(messageReader);

  if (!finiteCheck::isFinite(speed))
  {
    throw RefusedPayload("ParticleEmitter: speed is not finite");
  }

  setEffect(effect);
  setPlayOnStart(playOnStart);
  setPlaying(playing);
  setRestartSequence(restartSequence);
  setSpeed(speed);
  setDestroyWhenFinished(destroyWhenFinished);
  setVisibility(visibility);
}
