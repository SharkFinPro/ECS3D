#ifndef FRAMEBUDGET_H
#define FRAMEBUDGET_H

#include <functional>
#include <utility>

// The time one frame may spend on work that can wait. Nothing is spent right after beginFrame, so every frame gets
// at least one piece done. A run inside another would count twice, so none may be nested.
class FrameBudget {
public:
  // clock answers in seconds and only ever rises.
  explicit FrameBudget(const double seconds, std::function<double()> clock)
    : m_seconds(seconds), m_clock(std::move(clock))
  {}

  void beginFrame()
  {
    m_used = 0.0;
  }

  [[nodiscard]] bool spent() const
  {
    return m_used >= m_seconds;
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
    }
  };

  double m_seconds;
  std::function<double()> m_clock;
  double m_used = 0.0;
};

#endif //FRAMEBUDGET_H
