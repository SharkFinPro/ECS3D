#include "Animator.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "../../WireTypes.h"
#include "../Object.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <optional>
#include <string>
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

  float unitWeight(const float weight)
  {
    return finiteCheck::isFinite(weight) ? std::clamp(weight, 0.0f, 1.0f) : 1.0f;
  }

  // The state as a new sequence of it.
  AnimationState raised(AnimationState state, const float startPhase, const float blendSeconds, const std::uint64_t tick)
  {
    state.startTick = tick;
    state.startPhase = unitPhase(startPhase);
    state.blendSeconds = fadeTime(blendSeconds);
    ++state.sequence;

    return state;
  }

  AnimationState resumed(AnimationState state, const std::uint64_t pausedAt, const std::uint64_t tick)
  {
    state.startTick = state.startTick > pausedAt ? tick : state.startTick + (tick - pausedAt);

    return state;
  }

  void noteArrived(std::vector<AnimationState>& arrived, const AnimationState& current, const AnimationState& state)
  {
    if (state == current)
    {
      return;
    }

    if (arrived.size() == Animator::maxArrivedStates)
    {
      arrived.erase(arrived.begin());
    }

    arrived.push_back(state);
  }

  bool takeOnce(bool& taken, const AnimationState& state, const std::uint64_t tick, const float tickSeconds,
                const float duration)
  {
    if (taken || !finishedAt(state, static_cast<double>(tick), tickSeconds, duration))
    {
      return false;
    }

    taken = true;

    return true;
  }

  AnimationLayer unpackLayer(net::MessageReader& reader)
  {
    AnimationLayer layer;
    layer.maskBone = reader.readString();
    layer.weight = reader.read<float>();
    layer.syncToBase = reader.read<bool>();

    // Refused rather than clamped, as the speed is.
    if (!finiteCheck::isFinite(layer.weight) || layer.weight < 0.0f || layer.weight > 1.0f)
    {
      throw RefusedPayload("Animator: layer weight out of bounds");
    }

    try
    {
      // A project save throws for a name that is not UTF-8.
      static_cast<void>(nlohmann::json(layer.maskBone).dump());
    }
    catch (const nlohmann::json::exception&)
    {
      throw RefusedPayload("Animator: layer bone name is not UTF-8");
    }

    return layer;
  }

  AnimationLayer layerFromJSON(const Component& component, const nlohmann::json& entry)
  {
    if (!entry.is_object())
    {
      throw RefusedPayload("Animator: a layer is not an object");
    }

    AnimationLayer layer;

    if (const auto it = entry.find("maskBone"); it != entry.end())
    {
      if (!it->is_string())
      {
        throw RefusedPayload("Animator: maskBone is not a string");
      }

      layer.maskBone = it->get<std::string>();
    }

    if (const auto it = entry.find("weight"); it != entry.end())
    {
      if (!it->is_number() && !it->is_null())
      {
        throw RefusedPayload("Animator: weight is not a number");
      }

      layer.weight = componentField::readFloat(component, *it, "weight", layer.weight);
    }

    layer.syncToBase = componentField::readBool("Animator", entry, "syncToBase").value_or(layer.syncToBase);

    return layer;
  }

  std::optional<AnimationLayers> readLayers(const Component& component, const nlohmann::json& data)
  {
    const auto it = data.find("layers");
    if (it == data.end())
    {
      return std::nullopt;
    }

    if (!it->is_array() || it->size() >= maxAnimationLayers)
    {
      throw RefusedPayload("Animator: layers is not a list of at most 3");
    }

    AnimationLayers layers;
    for (const auto& layer : *it)
    {
      layers.push_back(layerFromJSON(component, layer));
    }

    return layers;
  }

  nlohmann::json layersToJSON(const AnimationLayers& layers)
  {
    auto data = nlohmann::json::array();

    for (const auto& layer : layers)
    {
      data.push_back({ { "maskBone", layer.maskBone }, { "weight", layer.weight },
                       { "syncToBase", layer.syncToBase } });
    }

    return data;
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
  loadVariable(m_layers);

  for (auto& runtime : m_layerRuntimes)
  {
    loadVariable(runtime.state);
  }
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

std::shared_ptr<const AnimationLayers> Animator::getLayers() const
{
  return m_layers.get();
}

void Animator::setLayers(AnimationLayers layers)
{
  layers.resize(std::min(layers.size(), maxAnimationLayers - 1));

  for (auto& layer : layers)
  {
    layer.weight = unitWeight(layer.weight);
  }

  for (std::size_t i = layers.size(); i < m_layerRuntimes.size(); ++i)
  {
    m_layerRuntimes[i].state.set(AnimationState{});
    m_layerRuntimes[i].finishedTaken = false;
    m_layerRuntimes[i].arrived.clear();
  }

  if (layers != *m_layers.get())
  {
    m_layers.set(std::make_shared<const AnimationLayers>(std::move(layers)));
  }
}

void Animator::setLayerWeight(const std::size_t layer, const float weight)
{
  const auto current = m_layers.get();
  if (layer == 0 || layer > current->size() || !finiteCheck::isFinite(weight)
      || (*current)[layer - 1].weight == unitWeight(weight))
  {
    return;
  }

  auto layers = *current;
  layers[layer - 1].weight = weight;
  setLayers(std::move(layers));
}

AnimationState Animator::getState() const
{
  return m_state.get();
}

Animator::LayerRuntime* Animator::runtimeOf(const std::size_t layer)
{
  return layer > 0 && layer <= m_layers.get()->size() ? &m_layerRuntimes[layer - 1] : nullptr;
}

AnimationState Animator::getLayerState(const std::size_t layer) const
{
  if (layer == 0)
  {
    return getState();
  }

  // A layer that does not exist has a blank runtime.
  return layer < maxAnimationLayers ? m_layerRuntimes[layer - 1].state.get() : AnimationState{};
}

std::vector<AnimationState> Animator::takeArrivedStates(const std::size_t layer)
{
  if (layer == 0)
  {
    return std::exchange(m_arrivedStates, {});
  }

  auto* runtime = runtimeOf(layer);

  return runtime ? std::exchange(runtime->arrived, {}) : std::vector<AnimationState>{};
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

  for (std::size_t i = 0; i < m_layers.get()->size(); ++i)
  {
    m_layerRuntimes[i].state.set(AnimationState{ .startTick = tick });
    m_layerRuntimes[i].finishedTaken = false;
  }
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

  m_state.set(resumed(m_state.get(), pausedAt, tick));

  for (std::size_t i = 0; i < m_layers.get()->size(); ++i)
  {
    m_layerRuntimes[i].state.set(resumed(m_layerRuntimes[i].state.get(), pausedAt, tick));
  }

  // The snapshot that follows a resume carries the state.
  markStateSent();

  return true;
}

bool Animator::takeFinished(const std::uint64_t tick, const float tickSeconds, const float duration)
{
  return takeOnce(m_finishedTaken, m_state.get(), tick, tickSeconds, duration);
}

bool Animator::takeLayerFinished(const std::size_t layer, const std::uint64_t tick, const float tickSeconds,
                                 const float duration)
{
  if (layer == 0)
  {
    return takeFinished(tick, tickSeconds, duration);
  }

  auto* runtime = runtimeOf(layer);

  return runtime && takeOnce(runtime->finishedTaken, runtime->state.get(), tick, tickSeconds, duration);
}

void Animator::continueFrom(const Animator& source)
{
  m_sequenceRaised = source.m_sequenceRaised;
  m_glideUnsent = source.m_glideUnsent;
  m_started = source.m_started;
  m_finishedTaken = source.m_finishedTaken;
  m_requestedSpeed = source.m_requestedSpeed;

  for (std::size_t i = 0; i < m_layerRuntimes.size(); ++i)
  {
    m_layerRuntimes[i].finishedTaken = source.m_layerRuntimes[i].finishedTaken;
  }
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

void Animator::playOnLayer(const std::size_t layer, const uuids::uuid& clip, const float blendSeconds,
                           const float startPhase, const bool loop, const std::uint64_t tick)
{
  auto* runtime = runtimeOf(layer);
  if (layer != 0 && !runtime)
  {
    return;
  }

  auto state = getLayerState(layer);
  state.clip = clip;
  state.loop = loop;

  if (!runtime)
  {
    raise(state, startPhase, blendSeconds, tick);
    return;
  }

  runtime->state.set(raised(state, startPhase, blendSeconds, tick));
  runtime->finishedTaken = false;
}

void Animator::stopLayer(const std::size_t layer, const float blendSeconds, const std::uint64_t tick)
{
  playOnLayer(layer, uuids::uuid{}, blendSeconds, 0.0f, getLayerState(layer).loop, tick);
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
  m_state.set(raised(state, startPhase, blendSeconds, tick));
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
    { "loop", m_loop.getInitialValue() },
    { "layers", layersToJSON(*m_layers.getInitialValue()) }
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
  auto layers = readLayers(*this, componentData);

  if (layers)
  {
    setLayers(std::move(*layers));
  }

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

  const auto layers = m_layers.get();
  message.write(static_cast<std::uint8_t>(layers->size() + 1));
  packAnimationState(message, m_state.get());

  for (std::size_t i = 0; i < layers->size(); ++i)
  {
    const auto& layer = (*layers)[i];
    message.writeString(layer.maskBone);
    message.write(layer.weight);
    message.write(layer.syncToBase);
    packAnimationState(message, m_layerRuntimes[i].state.get());
  }
}

void Animator::unpack(net::MessageReader& messageReader)
{
  const auto states = unpackAuthored(messageReader);
  m_requestedSpeed.reset();

  noteArrived(m_arrivedStates, m_state.get(), states[0]);
  m_state.set(states[0]);

  for (std::size_t i = 0; i < m_layers.get()->size(); ++i)
  {
    auto& runtime = m_layerRuntimes[i];
    noteArrived(runtime.arrived, runtime.state.get(), states[i + 1]);
    runtime.state.set(states[i + 1]);
  }

  markStateSent();
}

Animator::LayerStates Animator::unpackAuthored(net::MessageReader& messageReader)
{
  const auto clip = messageReader.read<uuids::uuid>();
  const auto playOnStart = messageReader.read<bool>();
  const auto speed = messageReader.read<float>();
  const auto loop = messageReader.read<bool>();
  const auto count = messageReader.read<std::uint8_t>();
  if (count < 1 || count > maxAnimationLayers)
  {
    throw RefusedPayload("Animator: layer count out of bounds");
  }

  LayerStates states;
  states[0] = unpackAnimationState(messageReader);

  AnimationLayers layers;
  for (std::size_t i = 1; i < count; ++i)
  {
    layers.push_back(unpackLayer(messageReader));
    states[i] = unpackAnimationState(messageReader);
  }

  // Refused rather than clamped: the drift checksum hashes the packed bytes, so they must be kept as received.
  if (!finiteCheck::isFinite(speed) || speed < minSpeed || speed > maxSpeed)
  {
    throw RefusedPayload("Animator: speed out of bounds");
  }

  setClip(clip);
  setPlayOnStart(playOnStart);
  m_speed.set(speed);
  setLoop(loop);
  setLayers(std::move(layers));

  return states;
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
