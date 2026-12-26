#include "AudioSystem.h"
#include "AudioAttenuation.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/AudioSource.h>
#include <objects/components/Transform.h>
#include <algorithm>
#include <cmath>
#include <utility>

#include <glm/geometric.hpp>

namespace {
  // How much more audible a new sound must be to take a playing one's place, so two do not swap every frame.
  constexpr float playingBonus = 1.1f;
}

AudioSystem::AudioSystem(AudioEngine& engine)
  : m_engine(engine)
{}

AudioSystem::~AudioSystem()
{
  clear();
}

void AudioSystem::update(const SceneStatus status, const AudioSceneId& scene, const ObjectManager& objectManager,
                         const std::optional<AudioListenerPose>& listener, const AudioClipLookup& clips)
{
  if (status == SceneStatus::stopped || m_scene != scene)
  {
    clear();
    m_scene = scene;
  }

  if (status == SceneStatus::stopped)
  {
    return;
  }

  if (listener)
  {
    m_engine.setListener(listener->position, listener->forward, listener->up);

    if (std::isfinite(glm::dot(listener->position, listener->position)))
    {
      m_listenerPosition = listener->position;
    }
  }

  setPaused(status == SceneStatus::paused);
  ++m_frame;

  for (const auto& object : objectManager.getAllObjects())
  {
    visit(*object, clips);
  }

  forgetUnseen();

  if (!m_paused)
  {
    startMostAudible();
  }

  m_candidates.clear();
}

void AudioSystem::pause()
{
  setPaused(true);
}

void AudioSystem::setGroupVolume(const AudioGroup group, const float volume)
{
  if (isAudioGroup(group) && std::isfinite(volume))
  {
    m_groupVolumes[static_cast<std::size_t>(group)] = std::clamp(volume, 0.0f, 1.0f);
  }
}

void AudioSystem::clear()
{
  for (auto& [uuid, source] : m_sources)
  {
    stopVoice(source);
  }

  m_sources.clear();
  m_paused = false;
}

void AudioSystem::setPaused(const bool paused)
{
  if (paused == m_paused)
  {
    return;
  }

  m_paused = paused;

  for (auto& [uuid, source] : m_sources)
  {
    // Pausing frees an ended voice, after which it could no longer be told from a held one.
    if (paused && source.voice && !m_engine.isPlaying(source.voice))
    {
      stopVoice(source);
      source.finished = true;
    }

    m_engine.setPaused(source.voice, paused);
  }
}

void AudioSystem::visit(const Object& object, const AudioClipLookup& clips)
{
  const auto component = object.getComponent<AudioSource>(ComponentType::audioSource);
  const auto transform = object.getComponent<Transform>(ComponentType::transform);

  if (!component || !transform)
  {
    return;
  }

  Source& source = track(object.getUUID(), *component);

  if (!component->getPlaying())
  {
    stopVoice(source);
    source.finished = false;
    return;
  }

  if (source.voice && !m_paused && !m_engine.isPlaying(source.voice))
  {
    stopVoice(source);
    source.finished = true;
  }

  if (source.finished || source.clip.is_nil())
  {
    return;
  }

  const std::optional<AudioClipHandle> clip = clips(source.clip);
  if (!clip)
  {
    stopVoice(source);
    return;
  }

  // A playing voice holds its own samples, so it carries on while its clip reloads.
  if (!source.voice && !*clip)
  {
    return;
  }

  Candidate candidate{ .uuid = object.getUUID(), .source = &source, .params = voiceParams(*component, *transform),
                       .clip = *clip };
  m_engine.update(source.voice, candidate.params);

  candidate.score = score(candidate.params, static_cast<bool>(source.voice));
  m_candidates.push_back(std::move(candidate));
}

AudioSystem::Source& AudioSystem::track(const uuids::uuid& uuid, const AudioSource& component)
{
  const auto [entry, added] = m_sources.try_emplace(uuid);
  Source& source = entry->second;

  if (!added && (source.clip != component.getClip() || source.restartSequence != component.getRestartSequence()))
  {
    stopVoice(source);
    source.finished = false;
  }

  source.clip = component.getClip();
  source.restartSequence = component.getRestartSequence();
  source.seenFrame = m_frame;

  return source;
}

VoiceParams AudioSystem::voiceParams(const AudioSource& component, const Transform& transform) const
{
  return {
    .gain = component.getVolume() * m_groupVolumes[static_cast<std::size_t>(component.getGroup())],
    .pitch = component.getPitch(),
    .looping = component.getLoop(),
    .spatial = component.getSpatial(),
    .position = transform.getPosition(),
    .minDistance = component.getMinDistance(),
    .maxDistance = component.getMaxDistance()
  };
}

float AudioSystem::score(const VoiceParams& params, const bool hasVoice) const
{
  const float attenuation = params.spatial
    ? audioAttenuation(glm::distance(params.position, m_listenerPosition), params.minDistance, params.maxDistance)
    : 1.0f;

  return params.gain * attenuation * (hasVoice ? playingBonus : 1.0f);
}

void AudioSystem::stopVoice(Source& source)
{
  m_engine.stop(source.voice);
  source.voice = {};
}

void AudioSystem::forgetUnseen()
{
  std::erase_if(m_sources, [this](auto& entry) {
    if (entry.second.seenFrame == m_frame)
    {
      return false;
    }

    stopVoice(entry.second);
    return true;
  });
}

void AudioSystem::startMostAudible()
{
  const auto moreAudible = [](const Candidate& a, const Candidate& b) {
    if (a.score != b.score)
    {
      return a.score > b.score;
    }

    const bool aPlaying = static_cast<bool>(a.source->voice);

    return aPlaying != static_cast<bool>(b.source->voice) ? aPlaying : a.uuid < b.uuid;
  };

  const auto kept = std::min(m_candidates.size(), maxVoices);
  const auto firstDropped = m_candidates.begin() + static_cast<std::ptrdiff_t>(kept);

  if (kept < m_candidates.size())
  {
    std::nth_element(m_candidates.begin(), firstDropped, m_candidates.end(), moreAudible);
  }

  // The dropped ones first, so the engine never holds more than maxVoices for this system.
  for (auto it = firstDropped; it != m_candidates.end(); ++it)
  {
    stopVoice(*it->source);
    it->source->finished = !it->params.looping;
  }

  for (auto it = m_candidates.begin(); it != firstDropped; ++it)
  {
    if (!it->source->voice)
    {
      it->source->voice = m_engine.play(it->clip, it->params);
      // A clip the engine cannot play would otherwise be retried, and logged, every frame.
      it->source->finished = !it->source->voice;
    }
  }
}
