#ifndef QUERYCACHE_H
#define QUERYCACHE_H

#include "BoundsTree.h"
#include <glm/vec3.hpp>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Object;
class ObjectManager;

// The bounds tree over one manager's colliders, updated when asked from what objectJournal names. Its
// candidates only narrow down who to test: the caller tests them on live data.
class QueryCache {
public:
  struct Candidate {
    Object* object;
    // Sorts as getAllObjects() does.
    uint64_t order;
    float entry;
  };

  // The manager's cache, up to date.
  [[nodiscard]] static QueryCache& of(ObjectManager& objectManager);

  // Every object a ray could hit, in the order to try them: nearest first, or list order when one of them has
  // to see exactly the hits before it. dir must be unit length. Valid until the next call.
  [[nodiscard]] const std::vector<Candidate>& alongRay(const glm::vec3& origin, const glm::vec3& dir,
                                                       float maxDistance);

  // alongRay for a box of these half extents carried along the ray.
  [[nodiscard]] const std::vector<Candidate>& alongBox(const glm::vec3& center, const glm::vec3& halfExtents,
                                                       const glm::vec3& dir, float maxDistance);

  // Every object a sphere could overlap, in list order. Valid until the next call.
  [[nodiscard]] const std::vector<Candidate>& nearSphere(const glm::vec3& center, float radius);

private:
  struct Entry {
    Object* object = nullptr;
    uint64_t order = 0;
  };

  BoundsTree m_tree;
  // Numbered as the tree's items are.
  std::vector<Entry> m_entries;
  std::vector<uint32_t> m_free;
  std::unordered_map<const Object*, uint32_t> m_entryOf;
  // Entries with no box, which every query tries.
  std::unordered_set<uint32_t> m_unbounded;
  bool m_scanned = false;
  uint64_t m_journalPosition = 0;
  // Scratch, kept to spare allocations.
  std::vector<const Object*> m_noted;
  std::unordered_set<const Object*> m_visited;
  std::vector<BoundsTree::Found> m_found;
  std::vector<Candidate> m_candidates;

  void sync(const ObjectManager& objectManager);
  void scan(const ObjectManager& objectManager);
  void revisit(const ObjectManager& objectManager);
  void refreshSubtree(const ObjectManager& objectManager, Object& object);
  void track(Object& object, uint64_t order);
  void drop(const Object* object);
  [[nodiscard]] uint32_t entryFor(Object& object, uint64_t order);
  void gather();
};

#endif //QUERYCACHE_H
