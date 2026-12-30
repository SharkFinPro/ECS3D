#ifndef OBJECTIDS_H
#define OBJECTIDS_H

#include <Protocol.h>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>
#include <uuid.h>

class ObjectManager;

// The short ids a stateDelta names objects by. The server owns the table and tells views every change to it in
// objectIds messages: (id, uuid) pairs, where a nil uuid retires the id. So a view holds what the server holds,
// whatever removed or brought back the objects.

class ServerObjectIds {
public:
  ServerObjectIds() = default;
  explicit ServerObjectIds(const uint32_t firstId) : m_nextId(firstId) {}

  // The object's id, assigned on the first call. nullopt once every id has been used.
  [[nodiscard]] std::optional<uint32_t> idFor(const uuids::uuid& uuid);

  // Retires the ids of objects the manager no longer holds. An id is never assigned again.
  void retireMissing(const ObjectManager& objectManager);

  // What changed since the last call, nullopt when nothing did.
  [[nodiscard]] std::optional<net::Message> takeUnsent();

  // The whole table, for a view that joins; nullopt when it is empty.
  [[nodiscard]] std::optional<net::Message> buildTable() const;

private:
  std::unordered_map<uuids::uuid, uint32_t> m_ids;
  std::vector<std::pair<uint32_t, uuids::uuid>> m_unsent;
  // 0 once the range is used up.
  uint32_t m_nextId = 1;
  bool m_reportedExhaustion = false;

  // The last retireMissing, which has nothing to do until the structure changes again.
  const ObjectManager* m_sweptManager = nullptr;
  uint64_t m_sweptRevision = 0;
};

class ViewObjectIds {
public:
  // Throws net::MessageError on a malformed message, before changing anything.
  void receive(const net::Message& message);

  [[nodiscard]] std::optional<uuids::uuid> uuidOf(uint32_t id) const;

  // For the end of a connection.
  void clear();

  [[nodiscard]] std::size_t count() const { return m_uuids.size(); }

private:
  std::unordered_map<uint32_t, uuids::uuid> m_uuids;
};

#endif //OBJECTIDS_H
