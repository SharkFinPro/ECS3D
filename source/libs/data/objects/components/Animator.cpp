#include "Animator.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "../../WireTypes.h"
#include "../Object.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <utility>

namespace {
  float unitPhase(const float phase)
  {
    return finiteCheck::isFinite(phase) ? std::clamp(phase, 0.0f, 1.0f) : 0.0f;
  }

  float fadeTime(const float seconds)
  {
    return finiteCheck::isFinite(seconds) && seconds > 0.0f ? seconds : 0.0f;
  }
}

Animator::Animator()
  : Component(ComponentType::animator)
{
  loadVariable(m_clip);
  loadVariable(m_playOnStart);
  loadVariable(m_speed);
  loadVariable(m_loop);
  loadVariable(m_state);
}

uuids::uuid Animator::getClip() const
{
  return m_clip.get();
}

void Animator::setClip(const uuids::uuid& clip)
{
  m_clip.set(clip);
}

bool Animator::getPlayOnStart() const
{
  return m_playOnStart.get();
}

void Animator::setPlayOnStart(const bool playOnStart)
{
  m_playOnStart.set(playOnStart);
}

float Animator::getSpeed() const
{
  return m_speed.get();
}

void Animator::setSpeed(const float speed)
{
  // Before the clamp: nan compares false against both bounds, so std::clamp hands it straight back.
  if (!finiteCheck::isFinite(speed))
  {
    return;
  }

  m_speed.set(std::clamp(speed, minSpeed, maxSpeed));
}

bool Animator::getLoop() const
{
  return m_loop.get();
}

void Animator::setLoop(const bool loop)
{
  m_loop.set(loop);
}

AnimationState Animator::getState() const
{
  return m_state.get();
}

std::vector<AnimationState> Animator::takeArrivedStates()
{
  return std::exchange(m_arrivedStates, {});
}

void Animator::noteArrived(const AnimationState& state)
{
  if (state == m_state.get())
  {
    return;
  }

  if (m_arrivedStates.size() == maxArrivedStates)
  {
    m_arrivedStates.erase(m_arrivedStates.begin());
  }

  m_arrivedStates.push_back(state);
}

AnimationState Animator::startState(const std::uint64_t tick) const
{
  AnimationState state;
  state.clip = getPlayOnStart() ? getClip() : uuids::uuid{};
  state.startTick = tick;
  state.speed = getSpeed();
  state.loop = getLoop();
  state.startPhase = state.speed < 0.0f ? 1.0f : 0.0f;

  return state;
}

void Animator::resetForStart(const std::uint64_t tick)
{
  m_state.set(startState(tick));
  markStateSent();
  m_started = true;
  m_finishedTaken = false;
  m_requestedSpeed.reset();
}

bool Animator::startIfNeeded(const std::uint64_t tick)
{
  if (m_started)
  {
    return false;
  }

  resetForStart(tick);

  return true;
}

bool Animator::resume(const std::uint64_t pausedAt, const std::uint64_t tick)
{
  if (!m_started)
  {
    return false;
  }

  auto state = m_state.get();
  state.startTick = state.startTick > pausedAt ? tick : state.startTick + (tick - pausedAt);

  m_state.set(state);
  // The snapshot that follows a resume carries the state.
  markStateSent();

  return true;
}

bool Animator::takeFinished(const std::uint64_t tick, const float tickSeconds, const float duration)
{
  if (m_finishedTaken || !finishedAt(m_state.get(), static_cast<double>(tick), tickSeconds, duration))
  {
    return false;
  }

  m_finishedTaken = true;

  return true;
}

void Animator::continueFrom(const Animator& source)
{
  // Not the unsent flags: a copy goes out as a new object, whose first state a view shows at once.
  m_started = source.m_started;
  m_finishedTaken = source.m_finishedTaken;
  m_requestedSpeed = source.m_requestedSpeed;
}

void Animator::play(const uuids::uuid& clip, const float blendSeconds, const float startPhase, const std::uint64_t tick)
{
  auto state = m_state.get();
  state.clip = clip;

  raise(state, startPhase, blendSeconds, tick);
}

void Animator::stop(const float blendSeconds, const std::uint64_t tick)
{
  play(uuids::uuid{}, blendSeconds, 0.0f, tick);
}

void Animator::setSpeed(const float speed, const std::uint64_t tick, const float tickSeconds, const float duration)
{
  if (!finiteCheck::isFinite(speed))
  {
    return;
  }

  auto state = m_state.get();
  const float phase = phaseAt(state, static_cast<double>(tick), tickSeconds, duration);
  state.speed = std::clamp(speed, minSpeed, maxSpeed);
  m_requestedSpeed.reset();

  adjust(state, phase, 0.0f, tick);
}

void Animator::requestSpeed(const float speed)
{
  m_requestedSpeed = speed;
}

std::optional<float> Animator::getRequestedSpeed() const
{
  return m_requestedSpeed;
}

void Animator::setPhase(const float phase, const float seconds, const std::uint64_t tick)
{
  if (!finiteCheck::isFinite(phase))
  {
    return;
  }

  // Replaces a glide that is not sent yet, but not a fade.
  m_glideUnsent = false;
  adjust(m_state.get(), phase, seconds, tick);
  m_glideUnsent = true;
}

void Animator::markStateSent()
{
  m_sequenceRaised = false;
  m_glideUnsent = false;
}

void Animator::setLoop(const bool loop, const std::uint64_t tick, const float tickSeconds, const float duration)
{
  auto state = m_state.get();
  float phase = phaseAt(state, static_cast<double>(tick), tickSeconds, duration);

  // Looping wraps 1 to 0 and rounding picks a side, so on that boundary a new lap begins the way the clip plays.
  const bool atBoundary = phase <= phaseEndTolerance || phase >= 1.0 - phaseEndTolerance;

  if (state.loop && !loop && state.speed != 0.0f && atBoundary)
  {
    phase = state.speed > 0.0f ? 0.0f : 1.0f;
  }

  state.loop = loop;

  adjust(state, phase, 0.0f, tick);
}

void Animator::raise(AnimationState state, const float startPhase, const float blendSeconds, const std::uint64_t tick)
{
  state.startTick = tick;
  state.startPhase = unitPhase(startPhase);
  state.blendSeconds = fadeTime(blendSeconds);
  ++state.sequence;

  m_state.set(state);
  m_sequenceRaised = true;
  m_glideUnsent = false;
  m_finishedTaken = false;
}

void Animator::adjust(AnimationState state, const float startPhase, const float glideSeconds, const std::uint64_t tick)
{
  // Only the last state before a send goes out, so a fade or glide time not sent yet must not be overwritten.
  if (!m_sequenceRaised && !m_glideUnsent)
  {
    state.blendSeconds = fadeTime(glideSeconds);
  }

  state.startTick = tick;
  state.startPhase = unitPhase(startPhase);

  m_state.set(state);
}

nlohmann::json Animator::serialize()
{
  const auto clip = m_clip.getInitialValue();

  nlohmann::json data = {
    { "type", "Animator" },
    { "clip", clip.is_nil() ? "" : uuids::to_string(clip) },
    { "playOnStart", m_playOnStart.getInitialValue() },
    { "speed", m_speed.getInitialValue() },
    { "loop", m_loop.getInitialValue() }
  };

  return data;
}

void Animator::loadFromJSON(const nlohmann::json& componentData)
{
  // Everything is parsed before anything is assigned, so a bad field leaves the component as it was.
  constexpr const char* owner = "Animator";
  const auto clip = componentField::readUuid(owner, componentData, "clip");
  const auto playOnStart = componentField::readBool(owner, componentData, "playOnStart");
  const auto speed = componentField::readOptionalFloat(*this, componentData, "speed", getSpeed());
  const auto loop = componentField::readBool(owner, componentData, "loop");

  if (clip)
  {
    setClip(*clip);
  }

  if (playOnStart)
  {
    setPlayOnStart(*playOnStart);
  }

  if (speed)
  {
    setSpeed(*speed);
  }

  if (loop)
  {
    setLoop(*loop);
  }
}

void Animator::pack(net::Message& message) const
{
  message.write(ComponentType::animator);

  message.write(m_clip.get());
  message.write(m_playOnStart.get());
  message.write(m_speed.get());
  message.write(m_loop.get());
  packAnimationState(message, m_state.get());
}

void Animator::unpack(net::MessageReader& messageReader)
{
  const auto state = unpackAuthored(messageReader);
  m_requestedSpeed.reset();

  noteArrived(state);
  m_state.set(state);
  markStateSent();
}

AnimationState Animator::unpackAuthored(net::MessageReader& messageReader)
{
  const auto clip = messageReader.read<uuids::uuid>();
  const auto playOnStart = messageReader.read<bool>();
  const auto speed = messageReader.read<float>();
  const auto loop = messageReader.read<bool>();
  const auto state = unpackAnimationState(messageReader);

  // Refused rather than clamped: the drift checksum hashes the packed bytes, so they must be kept as received.
  if (!finiteCheck::isFinite(speed) || speed < minSpeed || speed > maxSpeed)
  {
    throw RefusedPayload("Animator: speed out of bounds");
  }

  setClip(clip);
  setPlayOnStart(playOnStart);
  m_speed.set(speed);
  setLoop(loop);

  return state;
}

void startAnimators(const std::vector<std::shared_ptr<Object>>& roots, const std::uint64_t tick)
{
  for (const auto& object : roots)
  {
    if (const auto animator = object->getComponent<Animator>(ComponentType::animator))
    {
      static_cast<void>(animator->startIfNeeded(tick));
    }

    startAnimators(object->getChildren(), tick);
  }
}
