#ifndef PARTICLEPLAYBACK_H
#define PARTICLEPLAYBACK_H

#include <objects/components/ParticleEmitter.h>
#include <scenes/SceneManager.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <uuid.h>

// Decides, once per frame, what the renderer does with one emitter's live particle instance. The bridge applies
// the returned actions in order: destroy first, then create, restart, setEmitting, advance and draw. A restart
// clears the emission state, so setEmitting is re-sent on every restart frame.

struct ParticlePreviewOverride
{
  bool paused = false;
  float speed = 1.0f;
  bool restartRequested = false;
};

struct ParticlePlaybackFrame
{
  SceneStatus sceneStatus = SceneStatus::stopped;
  float frameDelta = 0.0f;
  bool editor = false;
  bool previewEffects = false;
  bool selected = false;
  bool effectLoaded = true;
  bool effectLooping = true;
  bool finished = false;
  // Stands still and is not submitted: a looping effect beyond the particle distance.
  bool frozen = false;
  ParticlePreviewOverride preview{};
};

// A limit of 0 is no limit.
[[nodiscard]] inline bool beyondParticleDistance(const glm::vec3& emitter, const glm::vec3& camera, const float limit)
{
  return limit > 0.0f && glm::distance(emitter, camera) > limit;
}

// An amount of 0 draws nothing and keeps no playback state.
[[nodiscard]] inline bool dropsEveryParticle(const float amount)
{
  return amount <= 0.0f;
}

struct ParticleDistanceCull
{
  bool frozen = false;
  bool hidden = false;
};

// Too far away, a looping effect stands still. A finite one runs on in no view, so that it finishes.
[[nodiscard]] inline ParticleDistanceCull cullByParticleDistance(const bool distant, const bool effectLooping)
{
  return { .frozen = distant && effectLooping, .hidden = distant };
}

struct ParticlePlaybackActions
{
  bool destroy = false;
  bool create = false;
  bool restart = false;
  std::optional<bool> setEmitting;
  float advance = 0.0f;
  bool draw = false;
};

class ParticlePlayback
{
public:
  [[nodiscard]] ParticlePlaybackActions step(const ParticleEmitter& emitter, const ParticlePlaybackFrame& frame)
  {
    ParticlePlaybackActions actions;

    const bool stopped = frame.sceneStatus == SceneStatus::stopped;

    if (!isActive(emitter, frame, stopped))
    {
      if (m_exists)
      {
        actions.destroy = true;
        m_exists = false;
      }
      return actions;
    }

    const bool emitting = stopped || emitter.getPlaying();
    const bool preview = frame.editor && frame.selected;
    bool create = !m_exists;

    if (m_exists && emitter.getEffect() != m_effect)
    {
      actions.destroy = true;
      create = true;
    }

    if (create)
    {
      actions.create = true;
      actions.setEmitting = emitting;
      beginInstance(emitter, stopped, emitting);
    }
    else
    {
      bool restart = false;

      if (stopped != m_wasStopped)
      {
        restart = true;
        m_wasStopped = stopped;
        m_sequence = emitter.getRestartSequence();
      }
      else if (emitter.getRestartSequence() != m_sequence)
      {
        restart = true;
        m_sequence = emitter.getRestartSequence();
      }

      if (preview && frame.preview.restartRequested)
      {
        restart = true;
      }

      const bool waitingToReplay = stopped && frame.editor && frame.finished && !frame.effectLooping;
      if (restart || !waitingToReplay)
      {
        m_finishedTime = 0.0f;
      }
      else if (!(preview && frame.preview.paused))
      {
        m_finishedTime += sanitize(frame.frameDelta);
        if (m_finishedTime >= replayDelay)
        {
          restart = true;
          m_finishedTime = 0.0f;
        }
      }

      actions.restart = restart;

      if (restart || m_emitting != emitting)
      {
        actions.setEmitting = emitting;
        m_emitting = emitting;
      }
    }

    actions.draw = !frame.frozen;
    actions.advance = frame.frozen ? 0.0f : advanceFor(emitter, frame, preview);
    return actions;
  }

  [[nodiscard]] bool hasInstance() const
  {
    return m_exists;
  }

private:
  static constexpr float replayDelay = 1.0f;

  [[nodiscard]] static bool isActive(const ParticleEmitter& emitter, const ParticlePlaybackFrame& frame,
                                     const bool stopped)
  {
    if (emitter.getEffect().is_nil() || !frame.effectLoaded)
    {
      return false;
    }

    if (!stopped)
    {
      return true;
    }

    return frame.editor && (frame.selected || (frame.previewEffects && frame.effectLooping));
  }

  [[nodiscard]] static float sanitize(const float value)
  {
    return std::isfinite(value) && value > 0.0f ? value : 0.0f;
  }

  [[nodiscard]] static float advanceFor(const ParticleEmitter& emitter, const ParticlePlaybackFrame& frame,
                                        const bool preview)
  {
    if (frame.sceneStatus == SceneStatus::paused)
    {
      return 0.0f;
    }

    float advance = sanitize(frame.frameDelta) * sanitize(emitter.getSpeed());

    if (preview)
    {
      advance = frame.preview.paused ? 0.0f : advance * sanitize(frame.preview.speed);
    }

    return sanitize(advance);
  }

  void beginInstance(const ParticleEmitter& emitter, const bool stopped, const bool emitting)
  {
    m_exists = true;
    m_effect = emitter.getEffect();
    m_sequence = emitter.getRestartSequence();
    m_wasStopped = stopped;
    m_emitting = emitting;
    m_finishedTime = 0.0f;
  }

  bool m_exists = false;
  uuids::uuid m_effect{};
  std::uint32_t m_sequence = 0;
  bool m_wasStopped = true;
  bool m_emitting = false;
  float m_finishedTime = 0.0f;
};

#endif
