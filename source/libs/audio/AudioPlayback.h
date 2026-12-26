#ifndef AUDIOPLAYBACK_H
#define AUDIOPLAYBACK_H

#include "AudioClipCache.h"
#include "AudioEngine.h"
#include "AudioListenerSelection.h"
#include "AudioSystem.h"
#include <objects/ObjectManager.h>
#include <scenes/SceneManager.h>
#include <cstdint>
#include <filesystem>
#include <optional>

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
// Clips are kept until the scene, the project root or the asset reset count changes, or their record does.
class AudioPlayback {
public:
  explicit AudioPlayback(const AssetRegistry& assets, const AudioEngineConfig& config = {});

  void setProjectRoot(std::filesystem::path projectRoot);

  // Call once a frame.
  void update(const AudioFrame& frame);

  // From the window's state events. A minimized window can hold the frame loop, which would leave the voices playing
  // without updates, so they are held from here until the first update after it is restored.
  void windowStateChanged(bool minimized);

  // As AudioSystem::setGroupVolume.
  void setGroupVolume(AudioGroup group, float volume);

  [[nodiscard]] AudioEngine& engine();

  // Whether a clip the scene asked for has not arrived yet.
  [[nodiscard]] bool isLoading() const;

private:
  const AssetRegistry& m_assets;
  ObjectManager m_noObjects{nullptr};
  std::optional<AudioSceneId> m_scene;
  std::uint64_t m_assetResetCount = 0;
  bool m_minimized = false;
  // In this order: the system stops its voices while the engine is still there.
  AudioEngine m_engine;
  AudioClipCache m_clips;
  AudioSystem m_system;
};

#endif  // AUDIOPLAYBACK_H
