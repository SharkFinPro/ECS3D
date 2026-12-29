#include "AudioPlayback.h"
#include <Replication.h>
#include <SoundPreload.h>
#include <assets/AssetRegistry.h>
#include <algorithm>
#include <utility>

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

AudioListenerPose audioListenerFromView(const glm::mat4& view)
{
  const glm::mat4 world = glm::inverse(view);

  return {
    .position = glm::vec3(world[3]),
    .forward = -glm::normalize(glm::vec3(world[2])),
    .up = glm::normalize(glm::vec3(world[1]))
  };
}

AudioPlayback::AudioPlayback(const AssetRegistry& assets, const AudioEngineConfig& config,
                             AudioClipCache::Loader loader)
  : m_assets(assets), m_engine(config), m_clips(std::move(loader)), m_system(m_engine)
{}

void AudioPlayback::setProjectRoot(std::filesystem::path projectRoot)
{
  m_clips.setProjectRoot(std::move(projectRoot));
}

void AudioPlayback::update(const AudioFrame& frame, const std::chrono::steady_clock::time_point now)
{
  if (m_minimizedSinceUpdate)
  {
    m_system.discardWaitingOneShots();
    m_minimizedSinceUpdate = m_minimized;
  }

  if (m_scene != frame.scene || m_assetResetCount != frame.assetResetCount)
  {
    m_clips.reset();
    m_scene = frame.scene;
    m_assetResetCount = frame.assetResetCount;
  }

  m_clips.update(m_assets);

  SceneStatus status = frame.objects ? frame.status : SceneStatus::stopped;
  if (status == SceneStatus::running && m_minimized)
  {
    status = SceneStatus::paused;
  }

  const ObjectManager& objects = frame.objects ? *frame.objects : m_noObjects;
  const auto listener = status == SceneStatus::stopped
    ? std::nullopt
    : chooseAudioListener(objects, frame.playerSlot, frame.fallbackListener);

  m_system.update(status, frame.scene, objects, listener, [this](const uuids::uuid& uuid) {
    return m_clips.get(m_assets, uuid);
  }, now);

  // Every frame, so a reset or a changed record loads it again; after the system, so what is playing loads first.
  for (const auto& clip : m_preloads)
  {
    static_cast<void>(m_clips.get(m_assets, clip));
  }
}

void AudioPlayback::receive(const net::Message& message)
{
  if (message.getType() == net::MessageType::playSound)
  {
    m_system.play(replication::readPlaySound(message));
  }
  else if (message.getType() == net::MessageType::preloadSounds)
  {
    addPreloads(replication::readPreloadSounds(message));
  }
  else if (message.getType() == net::MessageType::sceneStatus
    && replication::parseSceneStatus(message) == SceneStatus::stopped)
  {
    m_system.discardOneShots();
    m_preloads.clear();
  }
}

void AudioPlayback::addPreloads(const std::vector<uuids::uuid>& clips)
{
  for (const auto& clip : clips)
  {
    if (m_preloads.size() < maxPreloadedSounds && std::ranges::find(m_preloads, clip) == m_preloads.end())
    {
      m_preloads.push_back(clip);
    }
  }
}

void AudioPlayback::windowStateChanged(const bool minimized)
{
  m_minimized = minimized;

  if (minimized)
  {
    m_minimizedSinceUpdate = true;
    m_system.pause();
  }
}

void AudioPlayback::setGroupVolume(const AudioGroup group, const float volume)
{
  m_system.setGroupVolume(group, volume);
}

AudioEngine& AudioPlayback::engine()
{
  return m_engine;
}

bool AudioPlayback::isLoading() const
{
  return m_clips.isLoading();
}
