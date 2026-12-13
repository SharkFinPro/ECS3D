#ifndef PARTICLEPREVIEWCONTROLS_H
#define PARTICLEPREVIEWCONTROLS_H

#include <ParticlePlayback.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <uuid.h>

// The viewport's local playback controls for the selected particle emitter. Nothing here is sent to the server.
class ParticlePreviewControls
{
public:
  static constexpr float minSpeed = 0.1f;
  static constexpr float maxSpeed = 4.0f;

  // A different emitter (or none) resets pause, speed and any pending restart.
  void retarget(const std::optional<uuids::uuid>& emitter)
  {
    if (emitter == m_target)
    {
      return;
    }

    m_target = emitter;
    reset();
  }

  // Clears pause, speed and any pending restart but keeps the target.
  void reset()
  {
    m_paused = false;
    m_speed = 1.0f;
    m_restartPending = false;
  }

  [[nodiscard]] const std::optional<uuids::uuid>& target() const
  {
    return m_target;
  }

  void togglePaused()
  {
    m_paused = !m_paused;
  }

  [[nodiscard]] bool paused() const
  {
    return m_paused;
  }

  void setSpeed(const float speed)
  {
    if (std::isfinite(speed))
    {
      m_speed = std::clamp(speed, minSpeed, maxSpeed);
    }
  }

  [[nodiscard]] float speed() const
  {
    return m_speed;
  }

  void requestRestart()
  {
    m_restartPending = true;
  }

  // A pending restart is reported once and then cleared.
  [[nodiscard]] ParticlePreviewOverride takeOverride()
  {
    if (!m_target)
    {
      return {};
    }

    ParticlePreviewOverride result;
    result.paused = m_paused;
    result.speed = m_speed;
    result.restartRequested = m_restartPending;
    m_restartPending = false;
    return result;
  }

private:
  std::optional<uuids::uuid> m_target;
  bool m_paused = false;
  float m_speed = 1.0f;
  bool m_restartPending = false;
};

// The effect the Particle Preview panel shows: the selected asset when it is an effect, else the selected emitter's
// effect when it has one.
[[nodiscard]] inline std::optional<uuids::uuid> particlePanelEffect(
  const std::optional<uuids::uuid>& selectedAsset, const bool selectedAssetIsEffect,
  const std::optional<uuids::uuid>& selectedEmitterEffect)
{
  if (selectedAsset && selectedAssetIsEffect)
  {
    return selectedAsset;
  }

  if (selectedEmitterEffect && !selectedEmitterEffect->is_nil())
  {
    return selectedEmitterEffect;
  }

  return std::nullopt;
}

// "1.25 s, 340 alive": the overlay's readout.
[[nodiscard]] inline std::string particlePreviewReadout(const float elapsedSeconds, const std::uint32_t alive)
{
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.2f s, %u alive", static_cast<double>(elapsedSeconds), alive);
  return buffer;
}

#endif
