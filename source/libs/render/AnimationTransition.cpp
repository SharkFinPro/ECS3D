#include "AnimationTransition.h"
#include <algorithm>
#include <cmath>

namespace {
  // A new phase this close to where the state already was is a change of speed.
  constexpr float samePhase = 1e-3f;

  // How far a time that began on a tick has come, 0..1.
  float progress(const double tick, const double start, const float tickSeconds, const float seconds)
  {
    return static_cast<float>(std::clamp((tick - start) * tickSeconds / seconds, 0.0, 1.0));
  }
}

float PlayedState::phaseAtTick(const double tick, const float tickSeconds, const float duration) const
{
  const float phase = phaseAt(state, tick, tickSeconds, duration);

  if (!(glideSeconds > 0.0f))
  {
    return phase;
  }

  // Linear: an eased glide toward a phase set again and again would stop and start.
  const float left = 1.0f - progress(tick, glideStart, tickSeconds, glideSeconds);

  return movePhase(phase, glideOffset * left, state.loop);
}

void PlayedState::settle(const double tick, const float tickSeconds)
{
  if (glideSeconds > 0.0f && progress(tick, glideStart, tickSeconds, glideSeconds) >= 1.0f)
  {
    glideSeconds = 0.0f;
  }
}

void AnimationTransition::start(const AnimationState& state)
{
  clear();
  m_current = PlayedState{ .state = state };
}

void AnimationTransition::clear()
{
  m_current.reset();
  m_from.reset();
  m_fadeSeconds = 0.0f;
}

bool AnimationTransition::keepsPose(const AnimationState& next, const bool resumed, const float tickSeconds) const
{
  // A fade still running has no single state to go on playing.
  return !resumed && m_current && isNewClip(next) && next.blendSeconds > 0.0f &&
         weight(static_cast<double>(next.startTick), tickSeconds) < 1.0f;
}

void AnimationTransition::takeOver(const AnimationState& next, const bool resumed, const float tickSeconds,
                                   const float duration)
{
  if (!m_current)
  {
    start(next);
  }
  else if (resumed)
  {
    resume(next);
  }
  else if (isNewClip(next))
  {
    changeClip(next, tickSeconds);
  }
  else
  {
    changePhase(next, tickSeconds, duration);
  }
}

void AnimationTransition::settle(const double tick, const float tickSeconds)
{
  if (weight(tick, tickSeconds) >= 1.0f)
  {
    m_fadeSeconds = 0.0f;
  }

  if (m_current)
  {
    m_current->settle(tick, tickSeconds);
  }

  if (m_from)
  {
    m_from->settle(tick, tickSeconds);
  }
}

const PlayedState* AnimationTransition::current() const
{
  return m_current ? &*m_current : nullptr;
}

const PlayedState* AnimationTransition::from() const
{
  return m_from ? &*m_from : nullptr;
}

float AnimationTransition::weight(const double tick, const float tickSeconds) const
{
  if (!(m_fadeSeconds > 0.0f))
  {
    return 1.0f;
  }

  const float t = progress(tick, m_fadeStart, tickSeconds, m_fadeSeconds);

  return t * t * (3.0f - 2.0f * t);
}

bool AnimationTransition::isNewClip(const AnimationState& next) const
{
  return next.sequence != m_current->state.sequence || next.clip != m_current->state.clip;
}

void AnimationTransition::resume(const AnimationState& next)
{
  const auto moved = next.startTick - m_current->state.startTick;

  m_current->state = next;
  m_current->glideStart += static_cast<double>(moved);
  m_fadeStart += static_cast<double>(moved);

  if (m_from)
  {
    m_from->state.startTick += moved;
    m_from->glideStart += static_cast<double>(moved);
  }
}

void AnimationTransition::changeClip(const AnimationState& next, const float tickSeconds)
{
  if (keepsPose(next, false, tickSeconds))
  {
    m_from.reset();
  }
  else
  {
    m_from = m_current;
  }

  m_fadeStart = static_cast<double>(next.startTick);
  m_fadeSeconds = next.blendSeconds;
  m_current = PlayedState{ .state = next };
}

void AnimationTransition::changePhase(const AnimationState& next, const float tickSeconds, const float duration)
{
  const auto tick = static_cast<double>(next.startTick);
  PlayedState played{ .state = next };

  if (next.blendSeconds > 0.0f)
  {
    const float shown = m_current->phaseAtTick(tick, tickSeconds, duration);
    played.glideOffset = phaseStep(next.startPhase, shown, next.loop);
    played.glideStart = tick;
    played.glideSeconds = next.blendSeconds;
  }
  else if (const float was = phaseAt(m_current->state, tick, tickSeconds, duration);
           std::abs(phaseStep(was, next.startPhase, next.loop)) <= samePhase)
  {
    played = *m_current;
    played.state = next;
  }

  m_current = played;
}
