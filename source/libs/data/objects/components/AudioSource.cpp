#include "AudioSource.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <optional>
#include <string>

namespace {
  constexpr const char* owner = "AudioSource";

  [[nodiscard]] std::optional<AudioGroup> readGroup(const nlohmann::json& data)
  {
    const auto it = data.find("group");
    if (it == data.end())
    {
      return std::nullopt;
    }

    if (!it->is_string())
    {
      throw RefusedPayload("AudioSource: group is not a string");
    }

    const auto group = audioGroupFromName(it->get<std::string>());
    if (!group.has_value())
    {
      throw RefusedPayload("AudioSource: unknown group");
    }

    return group;
  }

  template <typename Value, typename Argument>
  void assignIfRead(AudioSource& source, const std::optional<Value>& value, void (AudioSource::*setter)(Argument))
  {
    if (value)
    {
      (source.*setter)(*value);
    }
  }

  void setClamped(ComponentVariable<float>& variable, const float value, const float low, const float high)
  {
    // Before the clamp: nan compares false against both bounds, so std::clamp hands it straight back.
    if (finiteCheck::isFinite(value))
    {
      variable.set(std::clamp(value, low, high));
    }
  }
}

AudioSource::AudioSource()
  : Component(ComponentType::audioSource)
{
  loadVariable(m_clip);
  loadVariable(m_group);
  loadVariable(m_loop);
  loadVariable(m_volume);
  loadVariable(m_pitch);
  loadVariable(m_spatial);
  loadVariable(m_minDistance);
  loadVariable(m_maxDistance);
  loadVariable(m_playOnStart);
  loadVariable(m_playing);
  loadVariable(m_restartSequence);
}

uuids::uuid AudioSource::getClip() const
{
  return m_clip.get();
}

void AudioSource::setClip(const uuids::uuid& clip)
{
  m_clip.set(clip);
}

AudioGroup AudioSource::getGroup() const
{
  return m_group.get();
}

void AudioSource::setGroup(const AudioGroup group)
{
  if (isAudioGroup(group))
  {
    m_group.set(group);
  }
}

bool AudioSource::getLoop() const
{
  return m_loop.get();
}

void AudioSource::setLoop(const bool loop)
{
  m_loop.set(loop);
}

float AudioSource::getVolume() const
{
  return m_volume.get();
}

void AudioSource::setVolume(const float volume)
{
  setClamped(m_volume, volume, minVolume, maxVolume);
}

float AudioSource::getPitch() const
{
  return m_pitch.get();
}

void AudioSource::setPitch(const float pitch)
{
  setClamped(m_pitch, pitch, minPitch, maxPitch);
}

bool AudioSource::getSpatial() const
{
  return m_spatial.get();
}

void AudioSource::setSpatial(const bool spatial)
{
  m_spatial.set(spatial);
}

float AudioSource::getMinDistance() const
{
  return m_minDistance.get();
}

void AudioSource::setMinDistance(const float minDistance)
{
  setClamped(m_minDistance, minDistance, shortestDistance, longestDistance);
}

float AudioSource::getMaxDistance() const
{
  return std::max(m_maxDistance.get(), m_minDistance.get());
}

void AudioSource::setMaxDistance(const float maxDistance)
{
  setClamped(m_maxDistance, maxDistance, shortestDistance, longestDistance);
}

float AudioSource::getStoredMaxDistance() const
{
  return m_maxDistance.get();
}

bool AudioSource::getPlayOnStart() const
{
  return m_playOnStart.get();
}

void AudioSource::setPlayOnStart(const bool playOnStart)
{
  m_playOnStart.set(playOnStart);

  if (!m_playOnStart.isLive())
  {
    m_playing.set(playOnStart);
  }
}

bool AudioSource::getPlaying() const
{
  return m_playing.get();
}

void AudioSource::setPlaying(const bool playing)
{
  m_playing.set(playing);
}

std::uint32_t AudioSource::getRestartSequence() const
{
  return m_restartSequence.get();
}

void AudioSource::setRestartSequence(const std::uint32_t restartSequence)
{
  m_restartSequence.set(restartSequence);
}

void AudioSource::restart()
{
  // Unsigned, so passing the maximum wraps to zero.
  setRestartSequence(getRestartSequence() + 1u);
}

nlohmann::json AudioSource::serialize()
{
  const auto clip = m_clip.getInitialValue();
  const float minDistance = m_minDistance.getInitialValue();

  return {
    { "type", "AudioSource" },
    { "clip", clip.is_nil() ? "" : uuids::to_string(clip) },
    { "group", audioGroupName(m_group.getInitialValue()) },
    { "loop", m_loop.getInitialValue() },
    { "volume", m_volume.getInitialValue() },
    { "pitch", m_pitch.getInitialValue() },
    { "spatial", m_spatial.getInitialValue() },
    { "minDistance", minDistance },
    { "maxDistance", std::max(m_maxDistance.getInitialValue(), minDistance) },
    { "playOnStart", m_playOnStart.getInitialValue() },
    { "restartSequence", m_restartSequence.getInitialValue() }
  };
}

void AudioSource::loadFromJSON(const nlohmann::json& componentData)
{
  // Everything is parsed before anything is assigned, so a bad field leaves the component as it was.
  const auto clip = componentField::readUuid(owner, componentData, "clip");
  const auto group = readGroup(componentData);
  const auto loop = componentField::readBool(owner, componentData, "loop");
  const auto volume = componentField::readOptionalFloat(*this, componentData, "volume", getVolume());
  const auto pitch = componentField::readOptionalFloat(*this, componentData, "pitch", getPitch());
  const auto spatial = componentField::readBool(owner, componentData, "spatial");
  // The stored values, not the getters': a held max below the min must survive a bad read.
  const auto minDistance = componentField::readOptionalFloat(*this, componentData, "minDistance",
                                                             m_minDistance.get());
  const auto maxDistance = componentField::readOptionalFloat(*this, componentData, "maxDistance",
                                                             m_maxDistance.get());
  const auto playOnStart = componentField::readBool(owner, componentData, "playOnStart");
  const auto restartSequence = componentField::readRestartSequence(owner, componentData);

  assignIfRead(*this, clip, &AudioSource::setClip);
  assignIfRead(*this, group, &AudioSource::setGroup);
  assignIfRead(*this, loop, &AudioSource::setLoop);
  assignIfRead(*this, volume, &AudioSource::setVolume);
  assignIfRead(*this, pitch, &AudioSource::setPitch);
  assignIfRead(*this, spatial, &AudioSource::setSpatial);
  assignIfRead(*this, minDistance, &AudioSource::setMinDistance);
  assignIfRead(*this, maxDistance, &AudioSource::setMaxDistance);
  assignIfRead(*this, playOnStart, &AudioSource::setPlayOnStart);
  assignIfRead(*this, restartSequence, &AudioSource::setRestartSequence);
}

void AudioSource::pack(net::Message& message) const
{
  message.write(ComponentType::audioSource);

  message.write(m_clip.get());
  message.write(m_group.get());
  message.write(m_loop.get());
  message.write(m_volume.get());
  message.write(m_pitch.get());
  message.write(m_spatial.get());
  message.write(getMinDistance());
  // The stored max: a peer that unpacked the raised one would keep it after the min came back down.
  message.write(m_maxDistance.get());
  message.write(m_playOnStart.get());
  message.write(m_playing.get());
  message.write(m_restartSequence.get());
}

void AudioSource::unpack(net::MessageReader& messageReader)
{
  const auto clip = messageReader.read<uuids::uuid>();
  const auto group = messageReader.read<AudioGroup>();
  const auto loop = messageReader.read<bool>();
  const auto volume = messageReader.read<float>();
  const auto pitch = messageReader.read<float>();
  const auto spatial = messageReader.read<bool>();
  const auto minDistance = messageReader.read<float>();
  const auto maxDistance = messageReader.read<float>();
  const auto playOnStart = messageReader.read<bool>();
  const auto playing = messageReader.read<bool>();
  const auto restartSequence = messageReader.read<std::uint32_t>();

  if (!isAudioGroup(group))
  {
    throw RefusedPayload("AudioSource: unknown group");
  }

  componentField::requireFinite(volume, "AudioSource: volume is not finite");
  componentField::requireFinite(pitch, "AudioSource: pitch is not finite");
  componentField::requireFinite(minDistance, "AudioSource: minDistance is not finite");
  componentField::requireFinite(maxDistance, "AudioSource: maxDistance is not finite");

  setClip(clip);
  setGroup(group);
  setLoop(loop);
  setVolume(volume);
  setPitch(pitch);
  setSpatial(spatial);
  setMinDistance(minDistance);
  setMaxDistance(maxDistance);
  setPlayOnStart(playOnStart);
  setPlaying(playing);
  setRestartSequence(restartSequence);
}
