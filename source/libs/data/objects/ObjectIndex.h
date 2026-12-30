#ifndef OBJECTINDEX_H
#define OBJECTINDEX_H

#include "components/Component.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <uuid.h>

class Object;

// An object found in getAllObjects(). order grows with its place in that list.
struct ListedObject {
  Object* object;
  uint64_t order;
};

// An ObjectManager's uuid and name lookups and its per-component lists of placed objects. It holds no references:
// the manager removes an object before it lets go of it. Where keys repeat, the object first in getAllObjects()
// order wins, then the pending ones.
class ObjectIndex {
public:
  ObjectIndex() = default;
  ~ObjectIndex();

  ObjectIndex(const ObjectIndex&) = delete;
  ObjectIndex& operator=(const ObjectIndex&) = delete;

  // A repeated add keeps the first place, as the object's first position in the list does.
  void add(Object& object, bool pending);

  // Moves a pending object behind every placed one, adding it if it is not indexed.
  void place(Object& object);

  void remove(Object& object);

  // For leaving getAllObjects(): an object still waiting among the pending additions stays findable.
  void removePlaced(Object& object);

  // Re-reads the object's uuid and name. Object calls this after writing either.
  void refresh(Object& object);

  void clear();

  // The placed objects that own a component under type, in no particular order.
  [[nodiscard]] const std::vector<Object*>& objectsWith(ComponentType type) const;

  // Object calls these when a listed object gains or loses a component.
  void list(Object& object, ComponentType type);
  void unlist(Object& object, ComponentType type);

  // Constant time. Empty for an object not in getAllObjects(), pending additions included. The pointer is only
  // compared, so it may be of a dead object, as an objectJournal entry can be.
  [[nodiscard]] std::optional<ListedObject> findPlaced(const Object* object) const;

  [[nodiscard]] std::shared_ptr<Object> findByUUID(const uuids::uuid& uuid) const;

  [[nodiscard]] std::shared_ptr<Object> findByName(const std::string& name) const;

private:
  // Ordered by sequence, so the winner of a repeated key is at the front.
  using Bucket = std::set<std::pair<uint64_t, Object*>>;

  // The keys are the ones the object is filed under, which may be behind the object's own until refresh.
  struct Record {
    uuids::uuid uuid;
    std::string name;
    uint64_t sequence = 0;
  };

  // Set on a pending object's sequence, so it sorts after every placed one.
  static constexpr uint64_t pendingBit = uint64_t{1} << 63;

  std::unordered_map<Object*, Record> m_records;
  std::unordered_map<uuids::uuid, Bucket> m_byUUID;
  std::unordered_map<std::string, Bucket> m_byName;

  uint64_t m_nextSequence = 0;

  std::array<std::vector<Object*>, static_cast<std::size_t>(ComponentType::count)> m_objectsWith;

  void listAll(Object& object, uint64_t sequence);
  void unlistAll(Object& object);

  void file(Object& object, const Record& record);

  void unfile(Object& object, const Record& record);
};

#endif //OBJECTINDEX_H
