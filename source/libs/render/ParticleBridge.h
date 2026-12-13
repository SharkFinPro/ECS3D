#ifndef PARTICLEBRIDGE_H
#define PARTICLEBRIDGE_H

#include "ParticlePlayback.h"
#include <scenes/SceneManager.h>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>
#include <uuid.h>

namespace vke {
  class ParticleSystem;
}

class AssetRegistry;
class GpuAssetCache;
class ObjectManager;
class Transform;
struct ParticleEffect;

// What the app knows about the scene that the objects do not say.
struct ParticleFrameContext
{
  SceneStatus sceneStatus = SceneStatus::stopped;
  bool editor = false;
  bool previewEffects = false;
  ParticlePreviewOverride preview{};
  // The emitter `preview` applies to; it counts as selected even when the Highlight setting is off.
  std::optional<uuids::uuid> previewTarget;
};

// What the viewport's preview readout shows for one emitter's live instance.
struct ParticlePreviewStatus
{
  float elapsed = 0.0f;
  uint32_t alive = 0;
};

// The bridge does not use vke::ParticleSystem::isFinished: it stays false while the system is submitted every frame,
// since a readback is always in flight.
[[nodiscard]] inline bool particleLayerFinished(const bool looping, const float duration, const float time,
                                                const uint32_t alive)
{
  return !looping && time >= duration && alive == 0;
}

[[nodiscard]] inline ParticlePlaybackFrame particlePlaybackFrame(const ParticleFrameContext& context,
                                                                 const uuids::uuid& emitter, const bool highlighted)
{
  const bool isTarget = emitter == context.previewTarget;

  ParticlePlaybackFrame frame;
  frame.sceneStatus = context.sceneStatus;
  frame.editor = context.editor;
  frame.previewEffects = context.previewEffects;
  frame.selected = highlighted || isTarget;
  frame.preview = isTarget ? context.preview : ParticlePreviewOverride{};
  return frame;
}

// Turns every ParticleEmitter into one vke::ParticleSystem per effect layer: ParticlePlayback decides what happens
// to an emitter's instance each frame and this class carries it out. Call update from RenderSystem::variableUpdate,
// before the frame's render().
class ParticleBridge {
public:
  void update(const ObjectManager& objectManager, GpuAssetCache& assetCache,
              std::span<const uuids::uuid> highlightUUIDs, const ParticleFrameContext& context);

  // Empty when the emitter has no live systems; alive comes from a GPU readback a few frames late.
  [[nodiscard]] std::optional<ParticlePreviewStatus> previewStatus(const uuids::uuid& emitter) const;

private:
  struct Instance {
    ParticlePlayback playback;
    std::vector<std::shared_ptr<vke::ParticleSystem>> systems;
    // The effect body the systems were built from, or were last tried to be built from.
    std::shared_ptr<const ParticleEffect> effect;
    // The body whose failure was logged, so one broken body is reported once however often it is retried.
    std::shared_ptr<const ParticleEffect> reportedFailure;
    bool emitting = false;
    uint64_t lastSeenFrame = 0;

    void clear();
    void setEmitting(bool emit);
  };

  void step(const uuids::uuid& uuid, Instance& instance, const ParticleEmitter& emitter, const Transform& transform,
            const std::shared_ptr<const ParticleEffect>& effect, GpuAssetCache& assetCache,
            const ParticlePlaybackFrame& frame);

  // Creates a system for every layer of the effect; on a failure logs it, and the instance keeps no systems.
  void build(const uuids::uuid& uuid, Instance& instance, const std::shared_ptr<const ParticleEffect>& effect,
             GpuAssetCache& assetCache);

  // Moves existing systems to a changed effect body, keeping their live particles when the layer count matches.
  void refresh(const uuids::uuid& uuid, Instance& instance, const std::shared_ptr<const ParticleEffect>& effect,
               GpuAssetCache& assetCache);

  void reportFailure(const uuids::uuid& uuid, Instance& instance, const std::shared_ptr<const ParticleEffect>& effect,
                     const char* what);

  std::unordered_map<uuids::uuid, Instance> m_instances;
  std::optional<std::chrono::steady_clock::time_point> m_lastUpdate;
  uint64_t m_frame = 0;
  uint64_t m_seenResetCount = 0;
};

#endif //PARTICLEBRIDGE_H
