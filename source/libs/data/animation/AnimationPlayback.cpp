#include "AnimationPlayback.h"
#include "../WireTypes.h"
#include "../objects/components/Component.h"
#include <algorithm>
#include <cmath>

namespace {
  // Later versions may carry several layers.
  constexpr uint8_t layerCount = 1;

  // tickSeconds as a float can fall a little short, and a clip must finish on the same tick in both directions.
  double snapToEnd(const double raw)
  {
    if (raw <= phaseEndTolerance)
    {
      return 0.0;
    }

    return raw >= 1.0 - phaseEndTolerance ? 1.0 : raw;
  }

  float wrapPhase(const double raw)
  {
    const auto phase = static_cast<float>(raw - std::floor(raw));

    // A fraction just below 1 can round up to it as a float.
    return phase < 1.0f ? phase : 0.0f;
  }

  bool isSound(const AnimationState& state)
  {
    return std::isfinite(state.startPhase) && state.startPhase >= 0.0f && state.startPhase <= 1.0f &&
           std::isfinite(state.speed) && std::isfinite(state.blendSeconds) && state.blendSeconds >= 0.0f;
  }
}

double positionAt(const AnimationState& state, const double tick, const float tickSeconds, const float duration)
{
  double raw = state.startPhase;

  if (state.speed != 0.0f)
  {
    if (!(duration > 0.0f))
    {
      return (state.loop || state.speed < 0.0f) ? 0.0 : 1.0;
    }

    const double elapsed = std::max(0.0, tick - static_cast<double>(state.startTick)) * tickSeconds;
    raw += elapsed * state.speed / duration;

    if (!state.loop)
    {
      raw = snapToEnd(raw);
    }
  }

  return state.loop ? raw : std::clamp(raw, 0.0, 1.0);
}

float phaseAt(const AnimationState& state, const double tick, const float tickSeconds, const float duration)
{
  const double position = positionAt(state, tick, tickSeconds, duration);

  return state.loop ? wrapPhase(position) : static_cast<float>(position);
}

bool finishedAt(const AnimationState& state, const double tick, const float tickSeconds, const float duration)
{
  if (state.loop || state.clip.is_nil() || state.speed == 0.0f)
  {
    return false;
  }

  // Through phaseAt, so that this and the shown pose cannot disagree over rounding.
  return phaseAt(state, tick, tickSeconds, duration) == (state.speed > 0.0f ? 1.0f : 0.0f);
}

float phaseStep(const float from, const float to, const bool loop)
{
  double delta = static_cast<double>(to) - from;

  if (loop)
  {
    delta -= std::ceil(delta - 0.5);
  }

  return static_cast<float>(delta);
}

float movePhase(const float phase, const float by, const bool loop)
{
  const double moved = static_cast<double>(phase) + by;

  return loop ? wrapPhase(moved) : static_cast<float>(std::clamp(moved, 0.0, 1.0));
}

void packAnimationState(net::Message& message, const AnimationState& state)
{
  message.write(layerCount);
  message.write(state.clip);
  message.write(state.startTick);
  message.write(state.startPhase);
  message.write(state.speed);
  message.write(state.loop);
  message.write(state.blendSeconds);
  message.write(state.sequence);
}

AnimationState unpackAnimationState(net::MessageReader& reader)
{
  const auto layers = reader.read<uint8_t>();

  AnimationState state;
  state.clip = reader.read<uuids::uuid>();
  state.startTick = reader.read<uint64_t>();
  state.startPhase = reader.read<float>();
  state.speed = reader.read<float>();
  state.loop = reader.read<bool>();
  state.blendSeconds = reader.read<float>();
  state.sequence = reader.read<uint16_t>();

  if (layers != layerCount || !isSound(state))
  {
    throw RefusedPayload("animation state out of bounds");
  }

  return state;
}
