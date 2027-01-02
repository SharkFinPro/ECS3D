#include "TransformInterpolator.h"
#include "Replication.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/FiniteCheck.h"
#include "objects/components/RotationConvention.h"
#include "objects/components/Transform.h"
#include <Protocol.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <utility>

namespace {
  // Enough for the longest delay at 60 ticks a second, with room for a backlog.
  constexpr std::size_t maxSamples = 64;
  // How much of each new arrival's offset is taken over.
  constexpr double offsetSmoothing = 0.1;
  // An arrival this far from the estimate is a new timeline rather than jitter.
  constexpr double offsetSnap = 1.0;
  // How many updates with a new delta may find the render time past it before it is moved back.
  constexpr int maxLateArrivals = 3;
  // The most the render time runs faster and slower than local time to follow the estimate. It slows further,
  // since running ahead of the samples leaves nothing to blend. It jumps forward when further behind than renderSnap.
  constexpr double renderSpeedUp = 0.1;
  constexpr double renderSlowDown = 0.25;
  constexpr double renderSnap = 0.25;

  std::optional<uuids::uuid> editedTransform(const net::Message& message)
  {
    try
    {
      net::MessageReader reader(message);
      const auto uuid = uuids::uuid::from_string(reader.readString());

      return reader.read<ComponentType>() == ComponentType::transform ? uuid : std::nullopt;
    }
    catch (const std::exception&)
    {
      // A malformed edit is reported by the code that applies it.
      return std::nullopt;
    }
  }

  bool isFinitePart(const std::optional<glm::vec3>& part)
  {
    return !part || finiteCheck::isFinite(*part);
  }

  ViewMotion::Lookup motionTargets(const ObjectManager& objectManager)
  {
    return [&objectManager](const uuids::uuid& uuid)
    {
      const auto object = objectManager.getObjectByUUID(uuid);

      return object ? object->getComponent<Transform>(ComponentType::transform) : nullptr;
    };
  }
}

double steadyClockSeconds()
{
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

TransformInterpolator::TransformInterpolator(Clock clock)
  : m_clock(std::move(clock))
{}

void TransformInterpolator::setDelay(const double seconds)
{
  m_delay = std::max(seconds, 0.0);

  if (m_delay <= 0.0)
  {
    settleAndClear();
  }
}

void TransformInterpolator::beforeApply(const net::Message& message)
{
  // objectIds and motionSegments change nothing in the scene.
  if (message.getType() == net::MessageType::stateDelta || message.getType() == net::MessageType::objectIds ||
      message.getType() == net::MessageType::motionSegments)
  {
    return;
  }

  settle();

  if (message.getType() == net::MessageType::snapshot)
  {
    m_tracks.clear();
    dropEstimate();
    // The server sends the current ones after it.
    m_motion.clear();
    m_holds.clear();
  }
  else if (message.getType() == net::MessageType::sceneStatus)
  {
    if (const auto status = replication::parseSceneStatus(message); status && *status != m_status)
    {
      m_status = *status;
      if (m_status == SceneStatus::stopped)
      {
        m_motion.clear();
      }
      m_tracks.clear();
      m_holds.clear();
      dropEstimate();
    }
  }
  else if (message.getType() == net::MessageType::editComponent)
  {
    if (const auto object = editedTransform(message))
    {
      m_tracks.erase(*object);
      noteEcho(*object);
    }
  }
}

void TransformInterpolator::receive(const ObjectManager& objectManager, const net::Message& message,
                                    const ViewObjectIds& ids)
{
  if (m_delay <= 0.0 || m_status == SceneStatus::stopped)
  {
    settleAndClear();
    const auto applied = replication::unpackStateDelta(objectManager, message, ids);
    static_cast<void>(replication::readStateDelta(message, ids,
      [this](const replication::StateDeltaEntry& entry, const replication::StateDeltaClock& header) {
        m_motion.noteDelta(entry.uuid, header.tick);
      }));
    m_tickSeconds = applied.tickSeconds;
    m_lastServerTime = static_cast<double>(applied.tick) * static_cast<double>(applied.tickSeconds);
    releaseAfter(m_lastServerTime);
    return;
  }

  const auto clock = replication::readStateDelta(message, ids,
    [&](const replication::StateDeltaEntry& entry, const replication::StateDeltaClock& header) {
      const auto object = objectManager.getObjectByUUID(entry.uuid);
      const auto transform = object ? object->getComponent<Transform>(ComponentType::transform) : nullptr;

      if (!transform || !isFinitePart(entry.position) || !isFinitePart(entry.rotation) || !isFinitePart(entry.scale))
      {
        return;
      }

      m_motion.noteDelta(entry.uuid, header.tick);
      const double tickSeconds = header.tickSeconds;
      // Read before addSample drops a sample of the same tick, so that what only it carried is kept.
      const auto newest = newestSample(entry.uuid, *transform);
      addSample(entry.uuid, transform,
                makeSample(static_cast<double>(header.tick) * tickSeconds,
                           entry.position.value_or(newest.position), entry.rotation.value_or(newest.rotation),
                           entry.scale.value_or(newest.scale)),
                tickSeconds);
    });

  m_tickSeconds = clock.tickSeconds;
  // A delta with no entries still moves the newest time on for every motion.
  m_motionSettled = false;
  observe(static_cast<double>(clock.tick) * static_cast<double>(clock.tickSeconds));
  releaseAfter(m_lastServerTime);
}

void TransformInterpolator::noteEditSent(const uuids::uuid& object, const ComponentType component)
{
  if (component != ComponentType::transform)
  {
    return;
  }

  auto& hold = m_holds[object];
  ++hold.unanswered;
  hold.releaseAt.reset();
}

void TransformInterpolator::noteEcho(const uuids::uuid& object)
{
  if (const auto it = m_holds.find(object); it != m_holds.end())
  {
    it->second.unanswered = std::max(it->second.unanswered - 1, 0);
    // The delta after the echo is the first to hold the edit.
    it->second.awaitingDelta = true;
    it->second.releaseAt.reset();
  }
}

void TransformInterpolator::releaseAfter(const double serverTime)
{
  for (auto& [object, hold] : m_holds)
  {
    if (std::exchange(hold.awaitingDelta, false))
    {
      hold.releaseAt = serverTime;
    }
  }
}

void TransformInterpolator::stopMotion()
{
  m_motion.clear();
  m_holds.clear();
}

void TransformInterpolator::receiveMotion(const ObjectManager& objectManager, const net::Message& message,
                                          const ViewObjectIds& ids)
{
  m_motion.receive(message, ids, motionTargets(objectManager));
  m_motionSettled = false;
}

void TransformInterpolator::showMotion(const ObjectManager& objectManager)
{
  // Also while paused, so that what a deleted or moved object had does not come back with it.
  m_motion.prune(motionTargets(objectManager));

  const auto shown = shownTime();
  if (!shown)
  {
    return;
  }

  const double time = *shown;
  std::erase_if(m_holds, [time](const auto& item) {
    return item.second.unanswered == 0 && item.second.releaseAt && time >= *item.second.releaseAt;
  });

  m_motion.show(time / static_cast<double>(m_tickSeconds), m_tickSeconds,
    [this](const uuids::uuid& uuid, Transform& transform, const MotionPose& pose, const bool ending)
    {
      writeMotion(uuid, transform, pose, ending);
    });
}

std::optional<double> TransformInterpolator::shownTime() const
{
  const bool delayed = m_delay > 0.0;
  if (m_status != SceneStatus::running || m_tickSeconds <= 0.0f || (delayed && !m_renderTime))
  {
    return std::nullopt;
  }

  return delayed ? std::min(*m_renderTime, m_lastServerTime + maxMotionLead) : m_lastServerTime;
}

std::optional<ShownTick> TransformInterpolator::shownTick() const
{
  const auto time = shownTime();
  if (!time)
  {
    return std::nullopt;
  }

  return ShownTick{ *time / static_cast<double>(m_tickSeconds), m_tickSeconds };
}

void TransformInterpolator::settleMotion(const std::optional<std::span<const uuids::uuid>> movers)
{
  if (m_status != SceneStatus::running || m_tickSeconds <= 0.0f)
  {
    return;
  }

  m_motion.peek(m_lastServerTime / static_cast<double>(m_tickSeconds), m_tickSeconds,
    [this, movers](const uuids::uuid& uuid, Transform& transform, const MotionPose& pose, const bool ending)
    {
      if (!movers || std::ranges::find(*movers, uuid) != movers->end())
      {
        writeMotion(uuid, transform, pose, ending);
      }
    });
}

void TransformInterpolator::writeMotion(const uuids::uuid& uuid, Transform& transform, const MotionPose& pose,
                                        const bool ending)
{
  if (std::ranges::find(m_edited, uuid) != m_edited.end() || m_holds.contains(uuid))
  {
    return;
  }

  // A track that still owns the transform keeps it through this write, so that its scale goes on blending.
  const auto it = m_tracks.find(uuid);
  const bool tracked = it != m_tracks.end() && owns(it->second, transform);

  // Its samples already lead on from the motion's end.
  if (ending && tracked)
  {
    return;
  }

  transform.setPosition(pose.position);
  transform.setRotation(pose.rotation);
  m_motionSettled = false;

  if (tracked)
  {
    it->second.stamp = transform.getLocalUpdateID();
  }
}

void TransformInterpolator::update()
{
  advanceRenderTime();

  if (!m_renderTime)
  {
    return;
  }

  const double time = *m_renderTime;

  m_settled = false;

  std::erase_if(m_tracks, [this, time](auto& item) {
    auto& track = item.second;
    auto& samples = track.samples;

    while (samples.size() > 1 && samples[1].time <= time)
    {
      samples.erase(samples.begin());
    }

    const auto shown = samples.size() > 1 ? blend(samples[0], samples[1], time) : samples[0];

    // At rest on its newest sample, it is kept a while so that a slower stream of updates still blends across.
    return !write(track, shown) || (samples.size() == 1 && time - samples[0].time > maxBlendGap);
  });
}

void TransformInterpolator::settle()
{
  settleTracks();
  if (!m_motionSettled)
  {
    settleMotion(std::nullopt);
    m_motionSettled = true;
  }
}

void TransformInterpolator::settle(const std::span<const uuids::uuid> movers)
{
  settleTracks();
  settleMotion(movers);
}

void TransformInterpolator::settleTracks()
{
  if (m_settled)
  {
    return;
  }

  std::erase_if(m_tracks, [this](auto& item) { return !write(item.second, item.second.samples.back()); });
  m_settled = true;
}

std::size_t TransformInterpolator::trackedCount() const
{
  return m_tracks.size();
}

std::size_t TransformInterpolator::writeCount() const
{
  return m_writes;
}

TransformInterpolator::Sample TransformInterpolator::makeSample(const double time, const glm::vec3& position,
                                                                const glm::vec3& rotation, const glm::vec3& scale)
{
  return { time, position, rotation, scale, eulerDegreesToQuat(rotation), false };
}

TransformInterpolator::Sample TransformInterpolator::blend(const Sample& from, const Sample& to, const double time)
{
  if (time <= from.time || to.teleport)
  {
    return from;
  }

  const auto t = static_cast<float>(std::min((time - from.time) / (to.time - from.time), 1.0));

  // What did not change keeps its exact value: a mix or an Euler round trip would nudge it.
  auto result = from;
  if (from.position != to.position)
  {
    result.position = glm::mix(from.position, to.position, t);
  }
  if (from.scale != to.scale)
  {
    result.scale = glm::mix(from.scale, to.scale, t);
  }
  if (from.rotation != to.rotation)
  {
    result.rotation = quatToEulerDegrees(glm::slerp(from.orientation, to.orientation, t));
  }

  return result;
}

bool TransformInterpolator::write(Track& track, const Sample& sample)
{
  const auto transform = track.transform.lock();
  if (!transform || transform->getLocalUpdateID() != track.stamp)
  {
    return false;
  }

  transform->setPosition(sample.position);
  transform->setRotation(sample.rotation);
  transform->setScale(sample.scale);
  track.stamp = transform->getLocalUpdateID();
  ++m_writes;

  return true;
}

bool TransformInterpolator::owns(const Track& track, const Transform& transform)
{
  return track.transform.lock().get() == &transform && track.stamp == transform.getLocalUpdateID();
}

TransformInterpolator::Sample TransformInterpolator::newestSample(const uuids::uuid& uuid,
                                                                  const Transform& transform) const
{
  const auto it = m_tracks.find(uuid);
  if (it != m_tracks.end() && !it->second.samples.empty() && owns(it->second, transform))
  {
    return it->second.samples.back();
  }

  // Without a live track the transform holds the newest value, or an edit made here.
  return makeSample(0.0, transform.getLocalPosition(), transform.getLocalRotation(), transform.getLocalScale());
}

void TransformInterpolator::addSample(const uuids::uuid& uuid, const std::shared_ptr<Transform>& transform,
                                      Sample sample, const double tickSeconds)
{
  m_settled = false;

  auto& track = m_tracks[uuid];
  auto& samples = track.samples;

  if (samples.empty() || !owns(track, *transform))
  {
    // At rest until one tick ago, holding what the object shows.
    track.transform = transform;
    track.stamp = transform->getLocalUpdateID();
    samples = { makeSample(sample.time - tickSeconds, transform->getLocalPosition(), transform->getLocalRotation(),
                           transform->getLocalScale()) };
  }
  else if (sample.time - samples.back().time > maxBlendGap)
  {
    auto held = samples.back();
    held.time = sample.time - tickSeconds;
    held.teleport = false;
    samples.push_back(held);
  }

  // A second delta for the same tick replaces the first.
  while (samples.size() > 1 && samples.back().time >= sample.time)
  {
    samples.pop_back();
  }

  const auto& previous = samples.back();
  const float distance = glm::distance(previous.position, sample.position);
  const auto seconds = static_cast<float>(sample.time - previous.time);
  sample.teleport = distance > teleportDistance && distance > teleportSpeed * seconds;

  samples.push_back(sample);

  if (samples.size() > maxSamples)
  {
    samples.erase(samples.begin());
  }
}

void TransformInterpolator::observe(const double serverTime)
{
  const double offset = m_clock() - serverTime;

  // A server time that goes back is another server's.
  const bool restarted = m_offset && serverTime < m_lastServerTime;
  if (!m_offset || restarted || std::abs(offset - *m_offset) > offsetSnap)
  {
    m_offset = offset;
  }
  else
  {
    *m_offset += offsetSmoothing * (offset - *m_offset);
  }

  if (restarted)
  {
    m_renderTime.reset();
  }

  m_lastServerTime = serverTime;
  m_arrivalOffset = offset;
  m_arrived = true;
}

void TransformInterpolator::advanceRenderTime()
{
  const double now = m_clock();
  const double frame = std::max(now - m_lastFrame, 0.0);
  m_lastFrame = now;

  if (!m_offset || reanchor())
  {
    return;
  }

  const double target = now - *m_offset - m_delay;
  if (!m_renderTime)
  {
    m_renderTime = target;
    return;
  }

  const double advanced = *m_renderTime + frame;
  const double behind = target - advanced;
  m_renderTime =
    behind > renderSnap ? target : advanced + std::clamp(behind, -renderSlowDown * frame, renderSpeedUp * frame);
}

bool TransformInterpolator::reanchor()
{
  if (!std::exchange(m_arrived, false) || !m_renderTime)
  {
    return false;
  }

  m_lateArrivals = *m_renderTime > m_lastServerTime ? m_lateArrivals + 1 : 0;
  if (m_lateArrivals < maxLateArrivals)
  {
    return false;
  }

  // Nothing moves back on screen: the objects already hold the newest samples from before this delta.
  m_lateArrivals = 0;
  m_offset = m_arrivalOffset;
  m_renderTime = m_lastServerTime - m_delay;
  return true;
}

void TransformInterpolator::dropEstimate()
{
  m_offset.reset();
  m_renderTime.reset();
  m_tickSeconds = 0.0f;
  m_arrived = false;
  m_lateArrivals = 0;
}

void TransformInterpolator::settleAndClear()
{
  settle();
  m_tracks.clear();
}
