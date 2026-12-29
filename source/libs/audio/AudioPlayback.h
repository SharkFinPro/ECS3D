#ifndef AUDIOPLAYBACK_H
#define AUDIOPLAYBACK_H

#include "AudioClipCache.h"
#include "AudioEngine.h"
#include "AudioListenerSelection.h"
#include "AudioSystem.h"
#include <Protocol.h>
#include <objects/ObjectManager.h>
#include <scenes/SceneManager.h>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>
#include <uuid.h>

#include <glm/mat4x4.hpp>

class AssetRegistry;

// What an app knows about the frame it is showing.
struct AudioFrame {
  SceneStatus status = SceneStatus::stopped;
  AudioSceneId scene;
  // Null when there is no scene, which is silent like a stopped one.
  const ObjectManager* objects = nullptr;
  std::optional<std::int32_t> playerSlot;
  std::optional<AudioListenerPose> fallbackListener;
  // Advances when asset files may have changed.
  std::uint64_t assetResetCount = 0;
};

// Where a camera with this view matrix is and faces.
[[nodiscard]] AudioListenerPose audioListenerFromView(const glm::mat4& view);

// An app's sound: the engine, the clips it loads and the scene's voices. The registry must outlive it.
//
// Clips are kept until the scene, the project root or the asset reset count changes, or their record does. A preloaded
// clip is then asked for again.
class AudioPlayback {
public:
  // An empty loader decodes the file; see AudioClipCache::Loader.
  explicit AudioPlayback(const AssetRegistry& assets, const AudioEngineConfig& config = {},
                         AudioClipCache::Loader loader = {});

  void setProjectRoot(std::filesystem::path projectRoot);

  // Call once a frame, after its messages.
  void update(const AudioFrame& frame,
              std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

  // Queues the sound of a playSound message, remembers the clips of a preloadSounds one, drops both and the playing
  // sounds on a stopped sceneStatus and ignores any other type. Call in message order. Throws net::MessageError for a
  // malformed playSound or preloadSounds.
  void receive(const net::Message& message);

  // From the window's state events. A minimized window can hold the frame loop, which would leave the voices playing
  // without updates, so they are held from here until the first update after it is restored.
  // Queued sounds that have not started by then are dropped rather than all played at once.
  void windowStateChanged(bool minimized);

  // As AudioSystem::setGroupVolume.
  void setGroupVolume(AudioGroup group, float volume);

  [[nodiscard]] AudioEngine& engine();

  // Whether a clip the scene asked for has not arrived yet.
  [[nodiscard]] bool isLoading() const;

private:
  void addPreloads(const std::vector<uuids::uuid>& clips);

  const AssetRegistry& m_assets;
  // At most maxPreloadedSounds, each once.
  std::vector<uuids::uuid> m_preloads;
  ObjectManager m_noObjects{nullptr};
  std::optional<AudioSceneId> m_scene;
  std::uint64_t m_assetResetCount = 0;
  bool m_minimized = false;
  bool m_minimizedSinceUpdate = false;
  // In this order: the system stops its voices while the engine is still there.
  AudioEngine m_engine;
  AudioClipCache m_clips;
  AudioSystem m_system;
};

#endif  // AUDIOPLAYBACK_H
