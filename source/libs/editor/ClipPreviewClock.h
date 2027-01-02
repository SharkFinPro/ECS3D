#ifndef CLIPPREVIEWCLOCK_H
#define CLIPPREVIEWCLOCK_H

#include <uuid.h>
#include <algorithm>
#include <cmath>
#include <optional>

// Where a previewed clip is. It only keeps time: previewing changes nothing of the scene or the project.
class ClipPreviewClock {
public:
  // In seconds. The time stays within it.
  void setDuration(const float duration)
  {
    m_duration = std::isfinite(duration) ? std::max(duration, 0.0f) : 0.0f;
    m_seconds = std::min(m_seconds, m_duration);
  }

  // From the end that this speed plays toward, it starts over.
  void play(const float speed = 1.0f)
  {
    if (atEnd(speed))
    {
      m_seconds = speed < 0.0f ? m_duration : 0.0f;
    }

    m_playing = true;
  }

  void pause() { m_playing = false; }

  void toggle(const float speed = 1.0f)
  {
    if (m_playing)
    {
      pause();
      return;
    }

    play(speed);
  }

  void scrub(const float seconds)
  {
    if (!std::isfinite(seconds))
    {
      return;
    }

    m_seconds = std::clamp(seconds, 0.0f, m_duration);
    pause();
  }

  // A negative speed plays backward.
  void advance(const float deltaSeconds, const float speed = 1.0f)
  {
    const float next = m_seconds + deltaSeconds * speed;

    if (!m_playing || !std::isfinite(next))
    {
      return;
    }

    if (m_loop)
    {
      m_seconds = wrapped(next);
      return;
    }

    m_seconds = std::clamp(next, 0.0f, m_duration);
    m_playing = !atEnd(speed);
  }

  void rewind()
  {
    m_seconds = 0.0f;
    pause();
  }

  void setLoop(const bool loop) { m_loop = loop; }

  [[nodiscard]] float seconds() const { return m_seconds; }

  [[nodiscard]] float duration() const { return m_duration; }

  [[nodiscard]] bool playing() const { return m_playing; }

  [[nodiscard]] bool loop() const { return m_loop; }

  [[nodiscard]] float phase() const { return m_duration > 0.0f ? m_seconds / m_duration : 0.0f; }

private:
  [[nodiscard]] bool atEnd(const float speed) const
  {
    return speed < 0.0f ? m_seconds <= 0.0f : m_seconds >= m_duration;
  }

  [[nodiscard]] float wrapped(const float seconds) const
  {
    if (m_duration <= 0.0f)
    {
      return 0.0f;
    }

    if (seconds >= 0.0f && seconds <= m_duration)
    {
      return seconds;
    }

    const float remainder = std::fmod(seconds, m_duration);

    return remainder < 0.0f ? remainder + m_duration : remainder;
  }

  float m_seconds = 0.0f;
  float m_duration = 0.0f;
  bool m_playing = false;
  bool m_loop = true;
};

// The clock of the selected clip's preview: another selection, also none, starts it over.
class SelectedClipClock {
public:
  void select(const std::optional<uuids::uuid>& asset)
  {
    if (asset != m_asset)
    {
      m_asset = asset;
      m_clock = {};
    }
  }

  [[nodiscard]] ClipPreviewClock& clock() { return m_clock; }

private:
  std::optional<uuids::uuid> m_asset;
  ClipPreviewClock m_clock;
};

#endif //CLIPPREVIEWCLOCK_H
