#ifndef PARTICLEBRIDGE_H
#define PARTICLEBRIDGE_H

#include "ParticlePlayback.h"
#include "PlayerViews.h"
#include <scenes/SceneManager.h>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <VulkanEngine/components/renderingManager/ViewMask.h>
#include <chrono>
#include <cstddef>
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
class RenderSceneCache;
class ScenePreviewOverlay;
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

// The Particle Preview panel plays whatever the scene is doing, so its frame always looks like a selected emitter in
// the stopped editor: one-shots repeat and only the panel's own controls pause it.
[[nodiscard]] inline ParticlePlaybackFrame isolatedParticlePlaybackFrame(const ParticlePreviewOverride& preview)
{
  ParticlePlaybackFrame frame;
  frame.sceneStatus = SceneStatus::stopped;
  frame.editor = true;
  frame.previewEffects = true;
  frame.selected = true;
  frame.preview = preview;
  return frame;
}

// Turns every ParticleEmitter into one vke::ParticleSystem per effect layer: ParticlePlayback decides what happens
// to an emitter's instance each frame and this class carries it out. Call update from RenderSystem::variableUpdate,
// before the frame's render().
class ParticleBridge {
public:
  // What update() caps: the share of each effect's particles (0 builds nothing) and the distance from camera past
  // which an effect is not drawn (0 is no limit). updateIsolated is never capped.
  void setLimits(float amount, float distance, const glm::vec3& camera);

  // renderScene must be refreshed this frame.
  void update(const RenderSceneCache& renderScene, GpuAssetCache& assetCache,
              std::span<const uuids::uuid> highlightUUIDs, const ParticleFrameContext& context, vke::ViewMask viewMask,
              const ScenePreviewOverlay* scenePreview = nullptr,
              const std::optional<PlayerViewer<vke::ViewMask>>& viewer = std::nullopt);

  // Plays one instance of the effect at the origin, drawn only in the views viewMask includes, whether or not a scene
  // is loaded. No effect releases the instance.
  void updateIsolated(const std::optional<uuids::uuid>& effect, GpuAssetCache& assetCache,
                      const ParticlePreviewOverride& preview, vke::ViewMask viewMask);

  // Empty when the emitter has no live systems; alive comes from a GPU readback a few frames late.
  [[nodiscard]] std::optional<ParticlePreviewStatus> previewStatus(const uuids::uuid& emitter) const;

  [[nodiscard]] std::optional<ParticlePreviewStatus> isolatedStatus() const;

private:
  struct Instance {
    ParticlePlayback playback;
    std::vector<std::shared_ptr<vke::ParticleSystem>> systems;
    // The effect body the systems were built from, or were last tried to be built from.
    std::shared_ptr<const ParticleEffect> effect;
    // The body whose failure was logged, so one broken body is reported once however often it is retried.
    std::shared_ptr<const ParticleEffect> reportedFailure;
    bool emitting = false;
    // The particle amount its systems are described with.
    float amount = 1.0f;
    uint64_t lastSeenFrame = 0;

    void clear();
    void setEmitting(bool emit);
  };

  void step(const uuids::uuid& uuid, Instance& instance, const ParticleEmitter& emitter, const glm::mat4& model,
            const std::shared_ptr<const ParticleEffect>& effect, GpuAssetCache& assetCache,
            const ParticlePlaybackFrame& frame, vke::ViewMask viewMask);

  // Forgets every effect, which re-describes its systems, after a reset released their textures or an asset edit may
  // have added or removed one.
  void applyAssetChanges(const GpuAssetCache& assetCache);

  // Makes every scene instance describe its systems again.
  void forgetSceneEffects();

  [[nodiscard]] static std::optional<ParticlePreviewStatus> statusOf(const Instance& instance);

  [[nodiscard]] static bool instanceFinished(const Instance& instance);

  // Creates a system for every layer of the effect; on a failure logs it, and the instance keeps no systems.
  void build(const uuids::uuid& uuid, Instance& instance, const std::shared_ptr<const ParticleEffect>& effect,
             GpuAssetCache& assetCache);

  // Moves existing systems to a changed effect body, keeping their live particles when the layer count matches.
  void refresh(const uuids::uuid& uuid, Instance& instance, const std::shared_ptr<const ParticleEffect>& effect,
               GpuAssetCache& assetCache);

  void reportFailure(const uuids::uuid& uuid, Instance& instance, const std::shared_ptr<const ParticleEffect>& effect,
                     const char* what);

  std::unordered_map<uuids::uuid, Instance> m_instances;
  Instance m_isolated;
  ParticleEmitter m_isolatedEmitter;
  float m_amount = 1.0f;
  float m_distance = 0.0f;
  glm::vec3 m_camera{ 0.0f };
  std::optional<std::chrono::steady_clock::time_point> m_lastUpdate;
  std::optional<std::chrono::steady_clock::time_point> m_isolatedLastUpdate;
  uint64_t m_frame = 0;
  uint64_t m_seenResetCount = 0;
  std::size_t m_seenRegistryVersion = 0;
};

#endif //PARTICLEBRIDGE_H
