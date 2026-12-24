#include "ParticleEmitter.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <limits>
#include <optional>
#include <string>

namespace {
  // Absent keeps the current value; an empty string is nil; anything else has to be a uuid.
  [[nodiscard]] std::optional<uuids::uuid> readEffect(const nlohmann::json& data)
  {
    const auto it = data.find("effect");
    if (it == data.end())
    {
      return std::nullopt;
    }

    if (!it->is_string())
    {
      throw RefusedPayload("ParticleEmitter: effect is not a string");
    }

    const std::string text = it->get<std::string>();
    if (text.empty())
    {
      return uuids::uuid{};
    }

    const auto parsed = uuids::uuid::from_string(text);
    if (!parsed.has_value())
    {
      throw RefusedPayload("ParticleEmitter: effect is not a uuid");
    }

    return *parsed;
  }

  [[nodiscard]] std::optional<bool> readBool(const nlohmann::json& data, const char* key)
  {
    const auto it = data.find(key);
    if (it == data.end())
    {
      return std::nullopt;
    }

    if (!it->is_boolean())
    {
      throw RefusedPayload(std::string("ParticleEmitter: ") + key + " is not a bool");
    }

    return it->get<bool>();
  }

  [[nodiscard]] std::optional<std::uint32_t> readRestartSequence(const nlohmann::json& data)
  {
    const auto it = data.find("restartSequence");
    if (it == data.end())
    {
      return std::nullopt;
    }

    constexpr std::uint64_t maxValue = std::numeric_limits<std::uint32_t>::max();

    if (it->is_number_unsigned() && it->get<std::uint64_t>() <= maxValue)
    {
      return static_cast<std::uint32_t>(it->get<std::uint64_t>());
    }

    if (it->is_number_integer() && !it->is_number_unsigned() && it->get<std::int64_t>() >= 0
        && static_cast<std::uint64_t>(it->get<std::int64_t>()) <= maxValue)
    {
      return static_cast<std::uint32_t>(it->get<std::int64_t>());
    }

    throw RefusedPayload("ParticleEmitter: restartSequence is not a uint32");
  }

  [[nodiscard]] std::optional<float> readSpeed(const Component& component, const nlohmann::json& data,
                                               const float current)
  {
    const auto it = data.find("speed");
    if (it == data.end())
    {
      return std::nullopt;
    }

    return componentField::readFloat(component, *it, "speed", current, componentField::NonNumber::skipped);
  }
}

ParticleEmitter::ParticleEmitter()
  : Component(ComponentType::particleEmitter)
{
  loadVariable(m_effect);
  loadVariable(m_playOnStart);
  loadVariable(m_playing);
  loadVariable(m_restartSequence);
  loadVariable(m_speed);
  loadVariable(m_destroyWhenFinished);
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

nlohmann::json ParticleEmitter::serialize()
{
  const auto effect = m_effect.getInitialValue();

  return {
    { "type", "ParticleEmitter" },
    { "effect", effect.is_nil() ? "" : uuids::to_string(effect) },
    { "playOnStart", m_playOnStart.getInitialValue() },
    { "restartSequence", m_restartSequence.getInitialValue() },
    { "speed", m_speed.getInitialValue() },
    { "destroyWhenFinished", m_destroyWhenFinished.getInitialValue() }
  };
}

void ParticleEmitter::loadFromJSON(const nlohmann::json& componentData)
{
  // Everything is parsed before anything is assigned, so a bad field leaves the component as it was. A "playing"
  // key from an older file is ignored: playing is runtime state, so the authored value follows playOnStart.
  const auto effect = readEffect(componentData);
  const auto playOnStart = readBool(componentData, "playOnStart");
  const auto restartSequence = readRestartSequence(componentData);
  const auto speed = readSpeed(*this, componentData, getSpeed());
  const auto destroyWhenFinished = readBool(componentData, "destroyWhenFinished");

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
}
