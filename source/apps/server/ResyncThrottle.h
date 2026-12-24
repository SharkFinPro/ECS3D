#ifndef RESYNCTHROTTLE_H
#define RESYNCTHROTTLE_H

#include <chrono>

// Bounds the snapshots refused edits can cause. One over the limit is owed rather than dropped, since it may be the
// only thing that repairs an honest editor's view.
class ResyncThrottle {
public:
  using TimePoint = std::chrono::steady_clock::time_point;

  static constexpr int resyncsPerWindow = 10;
  static constexpr auto window = std::chrono::seconds(10);

  // True when the resync may go now.
  [[nodiscard]] bool request(const TimePoint now)
  {
    if (now - m_windowStart >= window)
    {
      m_windowStart = now;
      m_sent = 0;
    }

    m_owed = m_sent >= resyncsPerWindow;
    if (!m_owed)
    {
      ++m_sent;
    }

    return !m_owed;
  }

  // True once, when an owed resync may go.
  [[nodiscard]] bool takeOwed(const TimePoint now)
  {
    return m_owed && now - m_windowStart >= window && request(now);
  }

private:
  TimePoint m_windowStart;
  int m_sent = 0;
  bool m_owed = false;
};

#endif //RESYNCTHROTTLE_H
