#include "ObjectIds.h"
#include "WireTypes.h"
#include "objects/ObjectManager.h"
#include "Log.h"

namespace {
  constexpr std::size_t pairBytes = sizeof(uint32_t) + sizeof(uuids::uuid);

  net::Message beginIds(const std::size_t count)
  {
    net::Message message(net::MessageType::objectIds);
    message.reserve(sizeof(uint32_t) + count * pairBytes);
    message.write(static_cast<uint32_t>(count));

    return message;
  }
}

std::optional<uint32_t> ServerObjectIds::idFor(const uuids::uuid& uuid)
{
  if (const auto existing = m_ids.find(uuid); existing != m_ids.end())
  {
    return existing->second;
  }

  if (m_nextId == 0)
  {
    if (!m_reportedExhaustion)
    {
      Log::error(LogCategory::server,
                 "Every object id has been used; new objects are left out of state deltas until a restart.");
      m_reportedExhaustion = true;
    }

    return std::nullopt;
  }

  const uint32_t id = m_nextId++;
  m_ids.emplace(uuid, id);
  m_unsent.emplace_back(id, uuid);

  return id;
}

void ServerObjectIds::retireMissing(const ObjectManager& objectManager)
{
  const auto revision = ObjectManager::structureRevision();
  if (m_sweptManager == &objectManager && m_sweptRevision == revision)
  {
    return;
  }

  m_sweptManager = &objectManager;
  m_sweptRevision = revision;

  std::erase_if(m_ids, [&](const auto& entry) {
    if (objectManager.getObjectByUUID(entry.first))
    {
      return false;
    }

    m_unsent.emplace_back(entry.second, uuids::uuid{});
    return true;
  });
}

std::optional<net::Message> ServerObjectIds::takeUnsent()
{
  if (m_unsent.empty())
  {
    return std::nullopt;
  }

  auto message = beginIds(m_unsent.size());
  for (const auto& [id, uuid] : m_unsent)
  {
    message.write(id);
    message.write(uuid);
  }

  m_unsent.clear();

  return message;
}

std::optional<net::Message> ServerObjectIds::buildTable() const
{
  if (m_ids.empty())
  {
    return std::nullopt;
  }

  auto message = beginIds(m_ids.size());
  for (const auto& [uuid, id] : m_ids)
  {
    message.write(id);
    message.write(uuid);
  }

  return message;
}

void ViewObjectIds::receive(const net::Message& message)
{
  net::MessageReader reader(message);
  const auto count = reader.read<uint32_t>();

  // Checked by division, so that a huge count cannot wrap, and before anything is allocated for it.
  if (reader.remaining() % pairBytes != 0 || reader.remaining() / pairBytes != count)
  {
    throw net::MessageError("Refused an objectIds message with a bad count");
  }

  std::vector<std::pair<uint32_t, uuids::uuid>> pairs;
  pairs.reserve(count);
  for (uint32_t i = 0; i < count; ++i)
  {
    const auto id = reader.read<uint32_t>();
    const auto uuid = reader.read<uuids::uuid>();

    if (id == 0)
    {
      throw net::MessageError("Refused an objectIds message naming id 0");
    }

    pairs.emplace_back(id, uuid);
  }

  for (const auto& [id, uuid] : pairs)
  {
    if (uuid.is_nil())
    {
      m_uuids.erase(id);
    }
    else
    {
      m_uuids.insert_or_assign(id, uuid);
    }
  }
}

std::optional<uuids::uuid> ViewObjectIds::uuidOf(const uint32_t id) const
{
  const auto entry = m_uuids.find(id);

  return entry == m_uuids.end() ? std::nullopt : std::optional(entry->second);
}

void ViewObjectIds::clear()
{
  m_uuids.clear();
}
