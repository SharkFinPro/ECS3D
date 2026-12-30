#include "MotionSegments.h"
#include "ObjectIds.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/components/FiniteCheck.h"
#include "objects/components/Transform.h"
#include <algorithm>

namespace {
  bool endsMotion(const MotionSpec& spec)
  {
    return spec.spin == glm::vec3(0) && spec.velocity == glm::vec3(0);
  }

  constexpr std::size_t entryBytes =
    sizeof(uint32_t) + sizeof(uint64_t) + 4 * sizeof(glm::vec3) + sizeof(float) + sizeof(MotionRepeat);
  // Far past any real run, and still an exact number of ticks as a double.
  constexpr uint64_t maxStartTick = uint64_t{1} << 48;

  // Nil at the root.
  uuids::uuid parentOf(const Transform& transform)
  {
    const auto* owner = transform.getOwner();
    const auto parent = owner ? owner->getParent() : nullptr;

    return parent ? parent->getUUID() : uuids::uuid{};
  }

  std::pair<uint32_t, MotionSegment> readEntry(net::MessageReader& reader)
  {
    const auto id = reader.read<uint32_t>();

    MotionSegment segment;
    segment.startTick = reader.read<uint64_t>();
    segment.base.position = reader.read<glm::vec3>();
    segment.base.rotation = reader.read<glm::vec3>();
    segment.spec.spin = reader.read<glm::vec3>();
    segment.spec.velocity = reader.read<glm::vec3>();
    segment.spec.period = reader.read<float>();
    segment.spec.repeat = reader.read<MotionRepeat>();

    const bool finite = finiteCheck::isFinite(segment.base.position) &&
      finiteCheck::isFinite(segment.base.rotation) && finiteCheck::isFinite(segment.spec.spin) &&
      finiteCheck::isFinite(segment.spec.velocity) && finiteCheck::isFinite(segment.spec.period);

    if (!finite || segment.spec.repeat > MotionRepeat::backAndForth || segment.startTick > maxStartTick)
    {
      throw net::MessageError("Refused a motionSegments message with a value out of range");
    }

    return { id, segment };
  }
}

net::Message buildMotionSegmentsMessage(const uint64_t holdUntil,
                                        const std::vector<std::pair<uint32_t, MotionSegment>>& segments)
{
  net::Message message(net::MessageType::motionSegments);
  message.write(holdUntil);
  message.write(static_cast<uint32_t>(segments.size()));

  for (const auto& [id, segment] : segments)
  {
    message.write(id);
    message.write(segment.startTick);
    message.write(segment.base.position);
    message.write(segment.base.rotation);
    message.write(segment.spec.spin);
    message.write(segment.spec.velocity);
    message.write(segment.spec.period);
    message.write(segment.spec.repeat);
  }

  return message;
}

void ViewMotion::receive(const net::Message& message, const ViewObjectIds& ids, const Lookup& targetOf)
{
  net::MessageReader reader(message);
  const auto holdUntil = reader.read<uint64_t>();
  const auto count = reader.read<uint32_t>();

  // Checked by division, so that a huge count cannot wrap, and before anything is allocated for it.
  if (holdUntil > maxStartTick || reader.remaining() % entryBytes != 0 || reader.remaining() / entryBytes != count)
  {
    throw net::MessageError("Refused a motionSegments message with a bad header");
  }

  std::vector<std::pair<uint32_t, MotionSegment>> entries;
  entries.reserve(count);
  for (uint32_t i = 0; i < count; ++i)
  {
    entries.push_back(readEntry(reader));
  }

  for (const auto& [id, segment] : entries)
  {
    const auto uuid = ids.uuidOf(id);
    const auto transform = uuid ? targetOf(*uuid) : nullptr;
    if (!transform)
    {
      continue;
    }

    auto& entry = m_objects[*uuid];
    entry.transform = transform;
    if (entry.queue.empty())
    {
      entry.holdUntil = holdUntil;
    }

    // A newer segment replaces those that would start with it or after it.
    std::erase_if(entry.queue,
                  [start = segment.startTick](const Queued& other) { return other.segment.startTick >= start; });
    entry.queue.push_back({ segment, parentOf(*transform) });

    if (entry.queue.size() > maxQueued)
    {
      // Not the first, which is the one on screen.
      entry.queue.erase(entry.queue.begin() + 1);
    }
  }
}

void ViewMotion::prune(const Lookup& targetOf)
{
  std::erase_if(m_objects, [&targetOf](auto& item) {
    const auto transform = targetOf(item.first);
    if (!transform)
    {
      return true;
    }

    item.second.transform = transform;
    const auto parent = parentOf(*transform);
    std::erase_if(item.second.queue, [&parent](const Queued& queued) { return queued.parent != parent; });

    return item.second.queue.empty();
  });
}

bool ViewMotion::showSegment(const uuids::uuid& uuid, const Entry& entry, const std::size_t index, const double at,
                             const float tickSeconds, const Show& draw)
{
  const auto& [segment, parent, superseded] = entry.queue[index];
  const double elapsed = at - static_cast<double>(segment.startTick);
  const auto transform = entry.transform.lock();
  if (elapsed < 0.0 || !transform || parentOf(*transform) != parent)
  {
    return false;
  }

  const bool ending = endsMotion(segment.spec);
  if (!superseded)
  {
    draw(uuid, *transform, constantMotionPose(segment.base, segment.spec, elapsed * tickSeconds), ending);
  }

  return ending;
}

void ViewMotion::show(const double tick, const float tickSeconds, const Show& draw)
{
  std::erase_if(m_objects, [&](auto& item) {
    auto& queue = item.second.queue;
    const double at = std::max(tick, static_cast<double>(item.second.holdUntil));
    while (queue.size() > 1 && static_cast<double>(queue[1].segment.startTick) <= at)
    {
      queue.erase(queue.begin());
    }

    // An ending is shown once: from there the state deltas own the object until a later segment starts.
    if (showSegment(item.first, item.second, 0, at, tickSeconds, draw))
    {
      queue.erase(queue.begin());
    }

    return queue.empty();
  });
}

void ViewMotion::noteDelta(const uuids::uuid& uuid, const uint64_t tick)
{
  const auto it = m_objects.find(uuid);
  if (it == m_objects.end())
  {
    return;
  }

  for (auto& queued : it->second.queue)
  {
    if (endsMotion(queued.segment.spec) && queued.segment.startTick <= tick)
    {
      queued.superseded = true;
    }
  }
}

void ViewMotion::peek(const double tick, const float tickSeconds, const Show& draw) const
{
  for (const auto& [uuid, entry] : m_objects)
  {
    const double at = std::max(tick, static_cast<double>(entry.holdUntil));
    std::size_t index = 0;
    while (index + 1 < entry.queue.size() && static_cast<double>(entry.queue[index + 1].segment.startTick) <= at)
    {
      ++index;
    }

    showSegment(uuid, entry, index, at, tickSeconds, draw);
  }
}

std::size_t ViewMotion::queuedCount() const
{
  std::size_t count = 0;
  for (const auto& [uuid, entry] : m_objects)
  {
    count += entry.queue.size();
  }

  return count;
}
