#include "ObjectIndex.h"
#include "Object.h"
#include "ObjectJournal.h"

namespace
{
  template<typename Map, typename Key>
  void unfileFrom(Map& map, const Key& key, const std::pair<uint64_t, Object*>& entry)
  {
    const auto bucket = map.find(key);
    if (bucket == map.end())
    {
      return;
    }

    bucket->second.erase(entry);

    if (bucket->second.empty())
    {
      map.erase(bucket);
    }
  }

  template<typename Map, typename Key>
  [[nodiscard]] std::shared_ptr<Object> firstOf(const Map& map, const Key& key)
  {
    const auto bucket = map.find(key);

    return bucket == map.end() ? nullptr : bucket->second.begin()->second->shared_from_this();
  }
}

ObjectIndex::~ObjectIndex()
{
  clear();
}

void ObjectIndex::add(Object& object, const bool pending)
{
  const auto [entry, inserted] = m_records.try_emplace(&object);
  if (!inserted)
  {
    return;
  }

  const uint64_t sequence = m_nextSequence++;
  entry->second = { object.getUUID(), object.getName(), pending ? sequence | pendingBit : sequence };

  file(object, entry->second);

  // An object handed to a second manager moves to that one's lists, so no list outlives its membership.
  if (object.m_listed)
  {
    object.m_index->unlistAll(object);
  }
  object.m_index = this;

  if (!pending)
  {
    listAll(object, sequence);
    objectJournal::note(&object);
  }
}

void ObjectIndex::place(Object& object)
{
  const auto entry = m_records.find(&object);
  if (entry == m_records.end())
  {
    add(object, false);
    return;
  }

  if ((entry->second.sequence & pendingBit) == 0)
  {
    return;
  }

  unfile(object, entry->second);
  entry->second.sequence = m_nextSequence++;
  file(object, entry->second);
  listAll(object, entry->second.sequence);
  objectJournal::note(&object);
}

void ObjectIndex::remove(Object& object)
{
  const auto entry = m_records.find(&object);
  if (entry == m_records.end())
  {
    return;
  }

  unfile(object, entry->second);
  m_records.erase(entry);
  objectJournal::note(&object);

  if (object.m_index == this)
  {
    unlistAll(object);
    object.m_index = nullptr;
  }
}

void ObjectIndex::removePlaced(Object& object)
{
  const auto entry = m_records.find(&object);

  if (entry != m_records.end() && (entry->second.sequence & pendingBit) == 0)
  {
    remove(object);
  }
}

void ObjectIndex::refresh(Object& object)
{
  const auto entry = m_records.find(&object);
  if (entry == m_records.end())
  {
    return;
  }

  Record& record = entry->second;
  const auto uuid = object.getUUID();
  const auto name = object.getName();

  if (record.uuid == uuid && record.name == name)
  {
    return;
  }

  unfile(object, record);
  record.uuid = uuid;
  record.name = name;
  file(object, record);
}

void ObjectIndex::clear()
{
  for (const auto& [object, record] : m_records)
  {
    if ((record.sequence & pendingBit) == 0)
    {
      objectJournal::note(object);
    }

    if (object->m_index == this)
    {
      object->m_listed = false;
      object->m_index = nullptr;
    }
  }

  for (auto& objects : m_objectsWith)
  {
    objects.clear();
  }

  m_records.clear();
  m_byUUID.clear();
  m_byName.clear();
}

const std::vector<Object*>& ObjectIndex::objectsWith(const ComponentType type) const
{
  static const std::vector<Object*> none;
  const auto index = static_cast<std::size_t>(type);

  return index < m_objectsWith.size() ? m_objectsWith[index] : none;
}

void ObjectIndex::list(Object& object, const ComponentType type)
{
  const auto index = static_cast<std::size_t>(type);
  auto& objects = m_objectsWith[index];

  object.m_listPositions[index] = static_cast<uint32_t>(objects.size());
  objects.push_back(&object);
}

void ObjectIndex::unlist(Object& object, const ComponentType type)
{
  const auto index = static_cast<std::size_t>(type);
  auto& objects = m_objectsWith[index];
  const uint32_t position = object.m_listPositions[index];

  Object* last = objects.back();
  objects[position] = last;
  last->m_listPositions[index] = position;
  objects.pop_back();
}

void ObjectIndex::listAll(Object& object, const uint64_t sequence)
{
  if (object.m_index != this || object.m_listed)
  {
    return;
  }

  object.m_listed = true;
  object.m_listOrder = sequence;

  for (const auto& [type, component] : object.getComponents())
  {
    list(object, type);
  }
}

void ObjectIndex::unlistAll(Object& object)
{
  if (!object.m_listed)
  {
    return;
  }

  object.m_listed = false;

  for (const auto& [type, component] : object.getComponents())
  {
    unlist(object, type);
  }
}

std::optional<ListedObject> ObjectIndex::findPlaced(const Object* object) const
{
  const auto entry = m_records.find(const_cast<Object*>(object));
  if (entry == m_records.end() || (entry->second.sequence & pendingBit) != 0)
  {
    return std::nullopt;
  }

  return ListedObject{ entry->first, entry->second.sequence };
}

std::shared_ptr<Object> ObjectIndex::findByUUID(const uuids::uuid& uuid) const
{
  return firstOf(m_byUUID, uuid);
}

std::shared_ptr<Object> ObjectIndex::findByName(const std::string& name) const
{
  return firstOf(m_byName, name);
}

void ObjectIndex::file(Object& object, const Record& record)
{
  m_byUUID[record.uuid].emplace(record.sequence, &object);
  m_byName[record.name].emplace(record.sequence, &object);
}

void ObjectIndex::unfile(Object& object, const Record& record)
{
  const std::pair<uint64_t, Object*> entry{ record.sequence, &object };

  unfileFrom(m_byUUID, record.uuid, entry);
  unfileFrom(m_byName, record.name, entry);
}
