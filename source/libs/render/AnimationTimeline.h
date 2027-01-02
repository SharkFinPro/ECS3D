#ifndef ANIMATIONTIMELINE_H
#define ANIMATIONTIMELINE_H

#include <animation/AnimationPlayback.h>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

// Which state of an object shows. Transforms are drawn a little in the past, so a state waits for its tick.
class AnimationTimeline {
public:
  static constexpr std::size_t maxQueued = 32;

  // The first one shows at once; a later one waits for advance to reach its startTick.
  void receive(const AnimationState& state)
  {
    if (const auto* last = newest(); last && *last == state)
    {
      return;
    }

    if (!m_shown)
    {
      takeOver(state);
      return;
    }

    std::erase_if(m_queued, [&state](const AnimationState& queued) { return queued.startTick >= state.startTick; });
    m_queued.push_back(state);

    if (m_queued.size() > maxQueued)
    {
      m_queued.erase(m_queued.begin());
    }
  }

  // Lets every state that has started by the tick take over, in order.
  void advance(const double tick)
  {
    const auto waiting = std::ranges::find_if(m_queued, [tick](const AnimationState& state) {
      return static_cast<double>(state.startTick) > tick;
    });

    for (auto it = m_queued.begin(); it != waiting; ++it)
    {
      takeOver(*it);
    }

    m_queued.erase(m_queued.begin(), waiting);
  }

  // Null before the first.
  [[nodiscard]] const AnimationState* shown() const
  {
    return m_shown ? &*m_shown : nullptr;
  }

  // The newest received: the last in the queue, else the one shown. Null before the first.
  [[nodiscard]] const AnimationState* newest() const
  {
    return m_queued.empty() ? shown() : &m_queued.back();
  }

  void clear()
  {
    m_shown.reset();
    m_queued.clear();
  }

private:
  void takeOver(const AnimationState& state)
  {
    m_shown = state;
  }

  std::optional<AnimationState> m_shown;
  std::vector<AnimationState> m_queued;   // ordered by startTick
};

#endif //ANIMATIONTIMELINE_H
