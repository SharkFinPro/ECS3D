#ifndef ANIMATIONTIMELINE_H
#define ANIMATIONTIMELINE_H

#include <animation/AnimationPlayback.h>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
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

    const double moved = movedBy(state);
    const Queued next{ state, showsFrom(state, moved), moved };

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

  // Tells of a frame that has no tick to draw, as while the scene is paused.
  void notePause()
  {
    // Before the first tick there is nothing a pause could have interrupted.
    m_paused = m_paused || m_tick.has_value();
  }

  // Lets every state that shows by the tick take over, in order, and hands each to visit(state, resumed). resumed: it
  // is the state before it, moved past a pause that the ticks have now jumped over.
  template <typename Visit>
  void advance(const double tick, Visit&& visit)
  {
    const auto waiting = std::ranges::find_if(m_queued, [tick](const Queued& queued) {
      return queued.showsFrom > tick;
    });

    for (auto it = m_queued.begin(); it != waiting; ++it)
    {
      const bool resumed = it->movedBy > 0.0 && (!m_tick || tick - *m_tick >= it->movedBy / 2.0);

      takeOver(it->state);
      visit(std::as_const(it->state), resumed);

      // Not on any advance: ticks from before the pause are still drawn for a few frames after it.
      m_paused = m_paused && !resumed;
    }

    m_queued.erase(m_queued.begin(), waiting);
    m_tick = tick;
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
    m_paused = false;
  }

private:
  struct Queued {
    AnimationState state;
    double showsFrom = 0.0;
    double movedBy = 0.0;   // ticks its start is past the same state's before it, else 0
  };

  // A resume sends the newest state again with its start moved by the time paused: by how much this one is that, else
  // 0. A script can send the same again too, so only after a pause that was drawn, or with no tick yet, is it one.
  [[nodiscard]] double movedBy(const AnimationState& state) const
  {
    const auto& last = *newest();
    auto moved = last;
    moved.startTick = state.startTick;

    if ((m_tick && !m_paused) || moved != state || state.startTick <= last.startTick)
    {
      return 0.0;
    }

    return static_cast<double>(state.startTick - last.startTick);
  }

  // Ticks go on from before the pause until the first delta after it, then jump by the time paused, so half of it tells
  // the two apart.
  [[nodiscard]] double showsFrom(const AnimationState& state, const double moved) const
  {
    const auto start = static_cast<double>(state.startTick);

    if (moved == 0.0)
    {
      return start;
    }

    return m_tick ? std::min(start, *m_tick + moved / 2.0) : 0.0;
  }

  void takeOver(const AnimationState& state)
  {
    m_shown = state;
  }

  std::optional<AnimationState> m_shown;
  std::vector<Queued> m_queued;   // ordered by startTick
  std::optional<double> m_tick;   // the last one advanced to
  bool m_paused = false;          // a pause was drawn that no resumed state has answered yet
};

#endif //ANIMATIONTIMELINE_H
