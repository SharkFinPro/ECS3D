#include "AudioSystem.h"
#include "AudioAttenuation.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/ObjectOrder.h>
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
  clearSources();
  discardOneShots();
}

void AudioSystem::update(const SceneStatus status, const AudioSceneId& scene, const ObjectManager& objectManager,
                         const std::optional<AudioListenerPose>& listener, const AudioClipLookup& clips,
                         const Clock::time_point now)
{
  const Clock::duration elapsed = now - m_lastUpdate;
  m_lastUpdate = now;

  if (status == SceneStatus::stopped)
  {
    clearSources();
    discardOneShots();
    return;
  }

  if (m_scene && *m_scene != scene)
  {
    clearSources();
    // One that no update has seen may have arrived after the change, so it is left for the new scene.
    discardOneShotsIf([](const OneShot& shot) { return shot.seen; });
  }

  m_scene = scene;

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

  // Ahead of the sources, so their clips are asked for first: loads run in request order and a one-shot's wait is
  // limited.
  for (auto& shot : m_oneShots)
  {
    visit(shot, clips, elapsed);
  }

  // In list order, which is the order clip loads are requested and voices are started in.
  for (const auto* object : objectsInListOrder(objectManager, ComponentType::audioSource))
  {
    visit(*object, clips);
  }

  forgetUnseen();

  if (!m_paused)
  {
    startMostAudible();
  }

  m_candidates.clear();
  forgetFinishedOneShots();
}

void AudioSystem::play(const OneShotSound& sound)
{
  const auto waiting = [](const OneShot& shot) { return !shot.voice; };

  if (static_cast<std::size_t>(std::ranges::count_if(m_oneShots, waiting)) >= maxWaitingOneShots)
  {
    m_oneShots.erase(std::ranges::find_if(m_oneShots, waiting));
  }

  m_oneShots.push_back({ .sound = sound, .sequence = ++m_lastSequence });
}

void AudioSystem::discardOneShots()
{
  discardOneShotsIf([](const OneShot&) { return true; });
}

void AudioSystem::discardWaitingOneShots()
{
  discardOneShotsIf([](const OneShot& shot) { return !shot.voice; });
}

void AudioSystem::discardOneShotsIf(bool (*matches)(const OneShot&))
{
  std::erase_if(m_oneShots, [this, matches](OneShot& shot) {
    const bool matched = matches(shot);
    if (matched)
    {
      stopVoice(shot.voice);
    }

    return matched;
  });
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

void AudioSystem::clearSources()
{
  for (auto& [uuid, source] : m_sources)
  {
    stopVoice(source.voice);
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
    holdVoice(source.voice, source.finished);
  }

  for (auto& shot : m_oneShots)
  {
    holdVoice(shot.voice, shot.finished);
  }
}

void AudioSystem::holdVoice(VoiceId& voice, bool& finished)
{
  // Pausing frees an ended voice, after which it could no longer be told from a held one.
  if (m_paused && voice && !m_engine.isPlaying(voice))
  {
    stopVoice(voice);
    finished = true;
  }

  m_engine.setPaused(voice, m_paused);
}

void AudioSystem::visit(const Object& object, const AudioClipLookup& clips)
{
  const auto component = object.findComponent<AudioSource>(ComponentType::audioSource);
  const auto transform = object.findComponent<Transform>(ComponentType::transform);

  if (!component || !transform)
  {
    return;
  }

  Source& source = track(object.getUUID(), *component);

  if (!component->getPlaying())
  {
    stopVoice(source.voice);
    source.finished = false;
    return;
  }

  if (source.voice && !m_paused && !m_engine.isPlaying(source.voice))
  {
    stopVoice(source.voice);
    source.finished = true;
  }

  if (source.finished || source.clip.is_nil())
  {
    return;
  }

  const std::optional<AudioClipHandle> clip = clips(source.clip);
  if (!clip)
  {
    stopVoice(source.voice);
    return;
  }

  // A playing voice holds its own samples, so it carries on while its clip reloads.
  if (!source.voice && !*clip)
  {
    return;
  }

  offer({ .uuid = object.getUUID(), .voice = &source.voice, .finished = &source.finished,
          .params = voiceParams(*component, *transform), .clip = *clip });
}

void AudioSystem::visit(OneShot& shot, const AudioClipLookup& clips, const Clock::duration elapsed)
{
  if (shot.voice && !m_paused && !m_engine.isPlaying(shot.voice))
  {
    shot.finished = true;
  }

  if (shot.finished)
  {
    return;
  }

  const std::optional<AudioClipHandle> clip = clips(shot.sound.clip);
  if (!clip)
  {
    shot.finished = true;
    return;
  }

  if (!shot.voice)
  {
    age(shot, elapsed);

    if (shot.finished || !*clip)
    {
      return;
    }
  }

  offer({ .sequence = shot.sequence, .voice = &shot.voice, .finished = &shot.finished,
          .params = voiceParams(shot.sound), .clip = *clip });
}

void AudioSystem::age(OneShot& shot, const Clock::duration elapsed) const
{
  // The time before the first update that saw it is not its own.
  shot.waited += shot.seen && !m_paused ? elapsed : Clock::duration{};
  shot.seen = true;
  shot.finished = shot.waited > maxOneShotWait;
}

void AudioSystem::offer(Candidate candidate)
{
  m_engine.update(*candidate.voice, candidate.params);

  candidate.score = score(candidate.params, static_cast<bool>(*candidate.voice));
  m_candidates.push_back(std::move(candidate));
}

AudioSystem::Source& AudioSystem::track(const uuids::uuid& uuid, const AudioSource& component)
{
  const auto [entry, added] = m_sources.try_emplace(uuid);
  Source& source = entry->second;

  if (!added && (source.clip != component.getClip() || source.restartSequence != component.getRestartSequence()))
  {
    stopVoice(source.voice);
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
    .gain = component.getVolume() * groupVolume(component.getGroup()),
    .pitch = component.getPitch(),
    .looping = component.getLoop(),
    .spatial = component.getSpatial(),
    .position = transform.getPosition(),
    .minDistance = component.getMinDistance(),
    .maxDistance = component.getMaxDistance()
  };
}

VoiceParams AudioSystem::voiceParams(const OneShotSound& sound) const
{
  return {
    .gain = sound.volume * groupVolume(sound.group),
    .pitch = sound.shape.pitch,
    .spatial = true,
    .position = sound.position,
    .minDistance = sound.shape.minDistance,
    .maxDistance = sound.shape.maxDistance
  };
}

float AudioSystem::groupVolume(const AudioGroup group) const
{
  return m_groupVolumes[static_cast<std::size_t>(group)];
}

float AudioSystem::score(const VoiceParams& params, const bool hasVoice) const
{
  const float attenuation = params.spatial
    ? audioAttenuation(glm::distance(params.position, m_listenerPosition), params.minDistance, params.maxDistance)
    : 1.0f;

  return params.gain * attenuation * (hasVoice ? playingBonus : 1.0f);
}

void AudioSystem::stopVoice(VoiceId& voice)
{
  m_engine.stop(voice);
  voice = {};
}

void AudioSystem::forgetUnseen()
{
  std::erase_if(m_sources, [this](auto& entry) {
    if (entry.second.seenFrame == m_frame)
    {
      return false;
    }

    stopVoice(entry.second.voice);
    return true;
  });
}

void AudioSystem::forgetFinishedOneShots()
{
  std::erase_if(m_oneShots, [this](OneShot& shot) {
    if (shot.finished)
    {
      stopVoice(shot.voice);
    }

    return shot.finished;
  });
}

void AudioSystem::startMostAudible()
{
  const auto moreAudible = [](const Candidate& a, const Candidate& b) {
    if (a.score != b.score)
    {
      return a.score > b.score;
    }

    const bool aPlaying = static_cast<bool>(*a.voice);
    if (aPlaying != static_cast<bool>(*b.voice))
    {
      return aPlaying;
    }

    return a.uuid != b.uuid ? a.uuid < b.uuid : a.sequence < b.sequence;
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
    stopVoice(*it->voice);
    *it->finished = !it->params.looping;
  }

  for (auto it = m_candidates.begin(); it != firstDropped; ++it)
  {
    if (!*it->voice)
    {
      *it->voice = m_engine.play(it->clip, it->params);
      // A clip the engine cannot play would otherwise be retried, and logged, every frame.
      *it->finished = !*it->voice;
    }
  }
}
