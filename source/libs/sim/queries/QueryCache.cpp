#include "QueryCache.h"
#include "ColliderBounds.h"
#include <objects/Object.h>
#include <objects/ObjectJournal.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <algorithm>
#include <memory>
#include <utility>

QueryCache& QueryCache::of(ObjectManager& objectManager)
{
  auto& slot = objectManager.queryCache();
  if (!slot)
  {
    slot = std::make_shared<QueryCache>();
  }

  auto& cache = *std::static_pointer_cast<QueryCache>(slot);
  cache.sync(objectManager);

  return cache;
}

void QueryCache::sync(const ObjectManager& objectManager)
{
  if (m_scanned && m_journalPosition == objectJournal::position())
  {
    return;
  }

  m_noted.clear();
  if (!m_scanned || !objectJournal::collectSince(m_journalPosition, m_noted))
  {
    scan(objectManager);
    return;
  }

  m_journalPosition = objectJournal::position();
  revisit(objectManager);
}

void QueryCache::scan(const ObjectManager& objectManager)
{
  m_scanned = true;
  m_journalPosition = objectJournal::position();
  m_entries.clear();
  m_free.clear();
  m_entryOf.clear();
  m_unbounded.clear();

  std::vector<std::pair<uint32_t, Bounds>> boxes;
  for (const auto& object : objectManager.getAllObjects())
  {
    const auto listed = objectManager.getIndex().findPlaced(object.get());
    if (!listed || !object->getComponents().contains(ComponentType::collider))
    {
      continue;
    }

    const uint32_t entry = entryFor(*object, listed->order);
    if (const auto bounds = queryBounds(*object))
    {
      boxes.emplace_back(entry, *bounds);
    }
    else
    {
      m_unbounded.insert(entry);
    }
  }

  m_tree.build(boxes);
}

void QueryCache::revisit(const ObjectManager& objectManager)
{
  m_visited.clear();

  for (const Object* noted : m_noted)
  {
    if (const auto listed = objectManager.getIndex().findPlaced(noted))
    {
      refreshSubtree(objectManager, *listed->object);
    }
    else
    {
      // It may be dead, so it is only forgotten.
      drop(noted);
    }
  }

  // An object spawned in this script pass is not listed yet, but can already carry listed ones.
  for (const auto& pending : objectManager.getPendingAdditions())
  {
    for (const auto& child : pending->getChildren())
    {
      refreshSubtree(objectManager, *child);
    }
  }
}

void QueryCache::refreshSubtree(const ObjectManager& objectManager, Object& object)
{
  if (!m_visited.insert(&object).second)
  {
    return;
  }

  if (const auto listed = objectManager.getIndex().findPlaced(&object))
  {
    track(object, listed->order);
  }

  for (const auto& child : object.getChildren())
  {
    refreshSubtree(objectManager, *child);
  }
}

uint32_t QueryCache::entryFor(Object& object, const uint64_t order)
{
  // The object may be a new one at a dead one's address, so an existing entry is written over too.
  const auto [slot, inserted] = m_entryOf.try_emplace(&object, 0u);
  if (inserted)
  {
    if (m_free.empty())
    {
      slot->second = static_cast<uint32_t>(m_entries.size());
      m_entries.emplace_back();
    }
    else
    {
      slot->second = m_free.back();
      m_free.pop_back();
    }
  }

  m_entries[slot->second] = { &object, order };

  return slot->second;
}

void QueryCache::track(Object& object, const uint64_t order)
{
  if (!object.getComponents().contains(ComponentType::collider))
  {
    drop(&object);
    return;
  }

  const uint32_t entry = entryFor(object, order);
  if (const auto bounds = queryBounds(object))
  {
    m_unbounded.erase(entry);
    m_tree.set(entry, *bounds);
  }
  else
  {
    m_tree.erase(entry);
    m_unbounded.insert(entry);
  }
}

void QueryCache::drop(const Object* object)
{
  const auto slot = m_entryOf.find(object);
  if (slot == m_entryOf.end())
  {
    return;
  }

  m_tree.erase(slot->second);
  m_unbounded.erase(slot->second);
  m_free.push_back(slot->second);
  m_entryOf.erase(slot);
}

void QueryCache::gather()
{
  m_candidates.clear();

  for (const auto& [item, entry] : m_found)
  {
    m_candidates.push_back({ m_entries[item].object, m_entries[item].order, entry });
  }

  for (const uint32_t item : m_unbounded)
  {
    m_candidates.push_back({ m_entries[item].object, m_entries[item].order, 0.0f });
  }
}

const std::vector<QueryCache::Candidate>& QueryCache::alongRay(const glm::vec3& origin, const glm::vec3& dir,
                                                               const float maxDistance)
{
  m_found.clear();
  m_tree.alongRay(origin, dir, maxDistance, m_found);
  gather();

  // A terrain raymarch steps differently for a different reach, so it has to be asked with the reach the list
  // order gives it. The analytic shapes answer alike in any order.
  if (m_unbounded.empty())
  {
    std::ranges::sort(m_candidates, {}, &Candidate::entry);
  }
  else
  {
    std::ranges::sort(m_candidates, {}, &Candidate::order);
  }

  return m_candidates;
}

const std::vector<QueryCache::Candidate>& QueryCache::alongBox(const glm::vec3& center, const glm::vec3& halfExtents,
                                                               const glm::vec3& dir, const float maxDistance)
{
  m_found.clear();
  m_tree.alongBox(center, halfExtents, dir, maxDistance, m_found);
  gather();
  // A cast measures each candidate on its own, so nearest first holds with unbounded entries too.
  std::ranges::sort(m_candidates, {}, &Candidate::entry);

  return m_candidates;
}

const std::vector<QueryCache::Candidate>& QueryCache::nearSphere(const glm::vec3& center, const float radius)
{
  m_found.clear();
  m_tree.nearSphere(center, radius, m_found);
  gather();
  std::ranges::sort(m_candidates, {}, &Candidate::order);

  return m_candidates;
}
