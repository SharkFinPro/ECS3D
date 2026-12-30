#include "ConstantMotionRunner.h"
#include "Object.h"
#include "ObjectManager.h"
#include "components/Component.h"
#include "components/ConstantMotion.h"
#include "components/Transform.h"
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
  return object.getComponents().contains(ComponentType::rigidBody);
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

  std::unordered_set<uuids::uuid> listed;
  for (const auto& object : objectManager.getAllObjects())
  {
    if (object->getComponents().contains(ComponentType::constantMotion))
    {
      m_objects.push_back(object.get());
      listed.insert(object->getUUID());
    }
  }

  // A component removed and added again starts over.
  std::erase_if(m_states, [&listed](const auto& item) { return !listed.contains(item.first); });

  return m_objects;
}

void ConstantMotionRunner::follow(State& state, const MotionSpec& spec, const MotionPose& current, const uint64_t tick,
                                  const float tickSeconds)
{
  // Exact on purpose: written holds what the transform read back, so any difference is another writer's.
  if (spec != state.segment.spec || current.position != state.written.position)
  {
    state.segment = { tick, current, spec };
  }
  else if (current.rotation != state.written.rotation)
  {
    state.segment.base.rotation =
      constantMotionBaseRotation(current.rotation, spec, secondsSince(state.segment, tick, tickSeconds));
  }

  state.written = current;
}

void ConstantMotionRunner::step(const ObjectManager& objectManager, const uint64_t tick, const float tickSeconds)
{
  // A write found here was made after the previous tick.
  const auto before = tick > 0 ? tick - 1 : 0;

  for (auto* object : objectsWithMotion(objectManager))
  {
    const auto motion = object->getComponent<ConstantMotion>(ComponentType::constantMotion);
    const auto transform = object->getComponent<Transform>(ComponentType::transform);

    if (!motion || !transform || !motion->isMoving() || constantMotion::ignoredByRigidBody(*object))
    {
      m_states.erase(object->getUUID());
      continue;
    }

    const auto spec = motion->getMotion();
    const auto current = poseOf(*transform);
    const auto [it, added] = m_states.try_emplace(object->getUUID(), State{{ before, current, spec }, current});
    auto& state = it->second;
    if (!added)
    {
      follow(state, spec, current, before, tickSeconds);
    }

    const auto pose =
      constantMotionPose(state.segment.base, state.segment.spec, secondsSince(state.segment, tick, tickSeconds));
    transform->setPosition(pose.position);
    transform->setRotation(pose.rotation);
    state.written = poseOf(*transform);
  }
}
