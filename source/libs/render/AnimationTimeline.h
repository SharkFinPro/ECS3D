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

  // The first one shows at once; a later one waits for advance to reach its startTick. One the server moved past a
  // pause shows as soon as the ticks are those after it, as the one before would count the pause as played.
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

    const Queued next{ state, showsFrom(state) };

    std::erase_if(m_queued, [&state](const Queued& queued) {
      const bool moved = queued.showsFrom < static_cast<double>(queued.state.startTick);

      return !moved && queued.state.startTick >= state.startTick;
    });
    m_queued.push_back(next);

    if (m_queued.size() > maxQueued)
    {
      m_queued.erase(m_queued.begin());
    }
  }

  // Lets every state that shows by the tick take over, in order.
  void advance(const double tick)
  {
    m_tick = tick;

    const auto waiting = std::ranges::find_if(m_queued, [tick](const Queued& queued) {
      return queued.showsFrom > tick;
    });

    for (auto it = m_queued.begin(); it != waiting; ++it)
    {
      takeOver(it->state);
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
    return m_queued.empty() ? shown() : &m_queued.back().state;
  }

  void clear()
  {
    m_shown.reset();
    m_queued.clear();
    m_tick.reset();
  }

private:
  struct Queued {
    AnimationState state;
    double showsFrom = 0.0;
  };

  // A resume sends the newest state again with its start moved by the time paused. Ticks go on from before the pause
  // until the first delta after it, then jump by that time, so half of it tells the two apart.
  [[nodiscard]] double showsFrom(const AnimationState& state) const
  {
    const auto start = static_cast<double>(state.startTick);
    const auto& last = *newest();
    auto moved = last;
    moved.startTick = state.startTick;

    if (moved != state || state.startTick <= last.startTick)
    {
      return start;
    }

    return m_tick ? std::min(start, *m_tick + (start - static_cast<double>(last.startTick)) / 2.0) : 0.0;
  }

  void takeOver(const AnimationState& state)
  {
    m_shown = state;
  }

  std::optional<AnimationState> m_shown;
  std::vector<Queued> m_queued;   // ordered by startTick
  std::optional<double> m_tick;   // the last one advanced to
};

#endif //ANIMATIONTIMELINE_H
