#include "StateDeltaStream.h"
#include "objects/components/Transform.h"

std::optional<net::Message> StateDeltaStream::next(const ObjectManager& objectManager, const SceneStatus status,
                                                   const replication::StateDeltaClock& clock,
                                                   const ConstantMotionRunner* motion, const bool animating)
{
  if (status == SceneStatus::stopped)
  {
    return std::nullopt;
  }

  // Read before packing, so a write made after it is never skipped by the next call.
  const auto packedAt = Transform::latestUpdateID();

  m_ids.retireMissing(objectManager);

  net::Message message(net::MessageType::stateDelta);
  const auto count = replication::packStateDelta(message, objectManager, m_ids, m_changedAfter, clock, motion);
  m_changedAfter = packedAt;

  const bool needsClock = animating || (motion && motion->isActive());
  if (count == 0 && !(needsClock && status == SceneStatus::running))
  {
    return std::nullopt;
  }

  return message;
}

std::optional<net::Message> StateDeltaStream::buildMotionSegments(const std::vector<ObjectMotionSegment>& segments,
                                                                  const uint64_t holdUntil)
{
  std::vector<std::pair<uint32_t, MotionSegment>> named;
  named.reserve(segments.size());

  for (const auto& [uuid, segment] : segments)
  {
    if (const auto id = m_ids.idFor(uuid))
    {
      named.emplace_back(*id, segment);
    }
  }

  if (named.empty())
  {
    return std::nullopt;
  }

  return buildMotionSegmentsMessage(holdUntil, named);
}
