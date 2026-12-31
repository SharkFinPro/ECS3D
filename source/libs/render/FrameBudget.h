#ifndef FRAMEBUDGET_H
#define FRAMEBUDGET_H

#include <algorithm>
#include <cstddef>
#include <functional>
#include <utility>

// The frame time loading aims for, and the bounds of its share: it moves on in a slow frame too, and a frame with
// time to spare still draws the loading screen.
inline constexpr double loadingFrameSeconds = 0.030;
inline constexpr double minLoadBudgetSeconds = 0.004;
// The floor behind a loading screen, where nobody sees a longer frame and the uploads are what the wait is for.
inline constexpr double coveredMinLoadBudgetSeconds = 0.015;
inline constexpr double maxLoadBudgetSeconds = 0.025;

// The next frame's load time: what the last frame left of loadingFrameSeconds without its loading.
// limitPeriodSeconds is the frame limit's, 0 without one. The limiter's wait cannot be told from work, so the target
// is past the period: the load time then grows until the frame really gets longer.
[[nodiscard]] inline double loadBudgetSeconds(const double frameSeconds, const double usedSeconds,
                                              const double limitPeriodSeconds, const double floorSeconds)
{
  const double target = std::max(loadingFrameSeconds, 1.1 * limitPeriodSeconds);

  return std::clamp(target - (frameSeconds - usedSeconds), floorSeconds, maxLoadBudgetSeconds);
}

// The time one frame may spend on work that can wait. Nothing is spent right after beginFrame, so every frame gets
// at least one piece done. A run inside another would count twice, so none may be nested.
class FrameBudget {
public:
  // clock answers in seconds and only ever rises.
  explicit FrameBudget(const double seconds, std::function<double()> clock)
    : m_seconds(seconds), m_clock(std::move(clock))
  {}

  void beginFrame(const double seconds)
  {
    m_seconds = seconds;
    m_used = 0.0;
  }

  [[nodiscard]] bool spent() const
  {
    return m_used >= m_seconds;
  }

  // The time of the runs since beginFrame.
  [[nodiscard]] double used() const
  {
    return m_used;
  }

  // The runs ever finished, thrown ones included.
  [[nodiscard]] std::size_t completed() const
  {
    return m_completed;
  }

  // Returns what work returns, and counts its time also when it throws.
  template <typename Work>
  decltype(auto) run(Work&& work)
  {
    const Charge charge{ *this, m_clock() };

    return std::forward<Work>(work)();
  }

private:
  struct Charge {
    FrameBudget& budget;
    double began;

    ~Charge()
    {
      budget.m_used += budget.m_clock() - began;
      ++budget.m_completed;
    }
  };

  double m_seconds;
  std::function<double()> m_clock;
  double m_used = 0.0;
  std::size_t m_completed = 0;
};

#endif //FRAMEBUDGET_H
