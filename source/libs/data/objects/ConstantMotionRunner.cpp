#include "ConstantMotionRunner.h"
#include "Object.h"
#include "ObjectManager.h"
#include "components/Component.h"
#include "components/ConstantMotion.h"
#include "components/RigidBody.h"
#include "components/Transform.h"
#include <cmath>
#include <unordered_set>

namespace {
  double secondsSince(const MotionSegment& segment, const uint64_t tick, const float tickSeconds)
  {
    return tick > segment.startTick ? static_cast<double>(tick - segment.startTick) * tickSeconds : 0.0;
  }

  MotionPose poseOf(const Transform& transform)
  {
    return { transform.getLocalPosition(), transform.getLocalRotation() };
  }
}

bool constantMotion::ignoredByRigidBody(const Object& object)
{
  const auto& components = object.getComponents();
  const auto found = components.find(ComponentType::rigidBody);

  return found != components.end() && !static_cast<const RigidBody&>(*found->second).isKinematic();
}

void ConstantMotionRunner::reset()
{
  m_states.clear();
  m_pausedAt.reset();
}

void ConstantMotionRunner::pause(const uint64_t tick)
{
  if (!m_pausedAt)
  {
    m_pausedAt = tick;
  }
}

void ConstantMotionRunner::resume(const uint64_t tick)
{
  if (!m_pausedAt)
  {
    return;
  }

  for (auto& [uuid, state] : m_states)
  {
    state.segment.startTick += tick - *m_pausedAt;
  }

  m_pausedAt.reset();
}

const std::vector<Object*>& ConstantMotionRunner::objectsWithMotion(const ObjectManager& objectManager)
{
  const auto revision = ObjectManager::structureRevision();
  if (m_manager == &objectManager && m_revision == revision)
  {
    return m_objects;
  }

  m_manager = &objectManager;
  m_revision = revision;
  m_objects.clear();

  for (const auto& object : objectManager.getAllObjects())
  {
    if (object->getComponents().contains(ComponentType::constantMotion))
    {
      m_objects.push_back(object.get());
    }
  }

  return m_objects;
}

ConstantMotionRunner::State* ConstantMotionRunner::follow(Object& object, Transform& transform, const uint64_t tick)
{
  const auto motion = object.findComponent<ConstantMotion>(ComponentType::constantMotion);
  if (!motion || !motion->isMoving() || constantMotion::ignoredByRigidBody(object))
  {
    return nullptr;
  }

  const auto spec = motion->getMotion();
  const auto current = poseOf(transform);
  const auto stamp = transform.getLocalUpdateID();
  const auto [it, added] = m_states.try_emplace(object.getUUID(), State{{ tick, current, spec }, current});
  auto& state = it->second;

  const auto parentObject = object.getParent();
  const auto parent = parentObject ? parentObject->getUUID() : uuids::uuid{};
  if (added)
  {
    state.parent = parent;
  }

  // A new state counts any write as another's: one made just before it may not have been sent.
  if (stamp != state.ownStamp)
  {
    state.externalStamp = stamp;
  }

  // Exact on purpose: written holds what the transform read back, so any difference is another writer's.
  const bool moved = current.position != state.written.position;
  const bool turned = current.rotation != state.written.rotation;

  // A pose is in the parent's space, so views need a segment for the new one even when its numbers are the same.
  if (spec != state.segment.spec || parent != state.parent)
  {
    state.segment = { tick, current, spec };
    state.stale = true;
    state.parent = parent;
  }
  else if (moved)
  {
    state.segment = { tick, current, spec };
    state.overwritten = true;
  }
  else if (turned)
  {
    state.segment.base.rotation =
      constantMotionBaseRotation(current.rotation, spec, secondsSince(state.segment, tick, m_tickSeconds));
    state.overwritten = true;
  }

  state.written = current;

  return &state;
}

void ConstantMotionRunner::step(const ObjectManager& objectManager, const uint64_t tick, const float tickSeconds)
{
  m_tickSeconds = tickSeconds;

  for (auto* object : objectsWithMotion(objectManager))
  {
    const auto transform = object->findComponent<Transform>(ComponentType::transform);
    // A write found here was made after the previous tick.
    auto* state = transform ? follow(*object, *transform, tick > 0 ? tick - 1 : 0) : nullptr;
    if (!state)
    {
      continue;
    }

    const auto pose =
      constantMotionPose(state->segment.base, state->segment.spec, secondsSince(state->segment, tick, tickSeconds));
    transform->setPosition(pose.position);
    transform->setRotation(pose.rotation);
    state->written = poseOf(*transform);
    state->ownStamp = transform->getLocalUpdateID();
  }
}

bool ConstantMotionRunner::isQuiet(const State& state, const uint64_t tick) const
{
  if (!state.writtenOverAt || m_tickSeconds <= 0.0f)
  {
    return true;
  }

  return static_cast<double>(tick - *state.writtenOverAt) >= std::round(quietSeconds / m_tickSeconds);
}

void ConstantMotionRunner::end(const uuids::uuid& uuid, const State& state, const Transform& transform,
                               const uint64_t tick, std::vector<ObjectMotionSegment>& out)
{
  if (state.published)
  {
    out.emplace_back(uuid, MotionSegment{ tick, poseOf(transform), {} });
  }
}

std::vector<ObjectMotionSegment> ConstantMotionRunner::sync(const ObjectManager& objectManager, const uint64_t tick)
{
  const auto now = m_pausedAt.value_or(tick);
  std::vector<ObjectMotionSegment> out;
  std::unordered_set<uuids::uuid> moving;

  for (auto* object : objectsWithMotion(objectManager))
  {
    const auto transform = object->findComponent<Transform>(ComponentType::transform);
    auto* state = transform ? follow(*object, *transform, now) : nullptr;
    if (!state)
    {
      continue;
    }

    moving.insert(object->getUUID());

    if (state->overwritten)
    {
      end(object->getUUID(), *state, *transform, now, out);
      state->published = false;
      state->writtenOverAt = now;
    }
    else if (state->published ? state->stale : isQuiet(*state, now))
    {
      out.emplace_back(object->getUUID(), state->segment);
      state->published = true;
      state->stale = false;
    }

    state->overwritten = false;
  }

  std::erase_if(m_states, [&](const auto& item) {
    if (moving.contains(item.first))
    {
      return false;
    }

    // An object that is gone needs no ending.
    const auto object = objectManager.getObjectByUUID(item.first);
    if (const auto transform = object ? object->template findComponent<Transform>(ComponentType::transform) : nullptr)
    {
      end(item.first, item.second, *transform, now, out);
      transform->markReparented();
    }

    return true;
  });

  return out;
}

std::vector<ObjectMotionSegment> ConstantMotionRunner::publishedSegments() const
{
  std::vector<ObjectMotionSegment> segments;
  for (const auto& [uuid, state] : m_states)
  {
    if (state.published)
    {
      segments.emplace_back(uuid, state.segment);
    }
  }

  return segments;
}

bool ConstantMotionRunner::isShownByViews(const uuids::uuid& uuid, const Transform& transform,
                                          const uint64_t changedAfter) const
{
  const auto it = m_states.find(uuid);

  return it != m_states.end() && it->second.published && it->second.ownStamp == transform.getLocalUpdateID() &&
    it->second.externalStamp <= changedAfter;
}
