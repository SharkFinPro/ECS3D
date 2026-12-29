#include "ObjectHandles.h"
#include "BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <algorithm>
#include <string_view>

std::vector<ObjectHandles::Slot> ObjectHandles::s_slots;
std::vector<uint32_t> ObjectHandles::s_free;
std::unordered_map<const Object*, uint32_t> ObjectHandles::s_slotByObject;
std::size_t ObjectHandles::s_sweepAt = ObjectHandles::firstSweepAt;

namespace {
  uint64_t makeHandle(const uint32_t index, const uint32_t generation)
  {
    return static_cast<uint64_t>(generation) << 32 | index;
  }
}

uint64_t ObjectHandles::acquire(const char* uuid)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager || !uuid)
  {
    return 0;
  }

  const auto parsed = uuids::uuid::from_string(std::string_view(uuid));
  if (!parsed.has_value())
  {
    return 0;
  }

  const auto object = objectManager->getObjectByUUID(parsed.value());
  if (!object)
  {
    return 0;
  }

  if (const auto held = s_slotByObject.find(object.get()); held != s_slotByObject.end())
  {
    const uint32_t index = held->second;
    const Slot& slot = s_slots[index];
    if (slot.object.lock() == object && slot.uuid == parsed.value())
    {
      return makeHandle(index, slot.generation);
    }

    // A later object at the same address, or the same one under a new uuid.
    release(index);
  }

  const uint32_t index = takeSlot();
  Slot& slot = s_slots[index];
  slot.object = object;
  slot.key = object.get();
  slot.uuid = parsed.value();
  s_slotByObject[object.get()] = index;

  return makeHandle(index, slot.generation);
}

std::shared_ptr<Object> ObjectHandles::resolve(const uint64_t handle)
{
  const auto index = static_cast<uint32_t>(handle);
  if (index >= s_slots.size() || s_slots[index].generation != static_cast<uint32_t>(handle >> 32))
  {
    return nullptr;
  }

  const Slot& slot = s_slots[index];
  auto object = slot.object.lock();
  if (!object || object->getManager() != BindingContext::getObjectManager() || !object->isRegistered()
      || object->getUUID() != slot.uuid)
  {
    return nullptr;
  }

  return object;
}

std::size_t ObjectHandles::slotCount()
{
  return s_slots.size();
}

void ObjectHandles::release(const uint32_t index)
{
  Slot& slot = s_slots[index];
  s_slotByObject.erase(slot.key);
  slot.object.reset();
  slot.key = nullptr;

  // Skips 0 on wrapping, so no handle is ever 0.
  if (++slot.generation == 0)
  {
    slot.generation = 1;
  }

  s_free.push_back(index);
}

void ObjectHandles::sweep()
{
  for (uint32_t index = 0; index < s_slots.size(); ++index)
  {
    if (!s_slots[index].key)
    {
      continue;
    }

    if (const auto object = s_slots[index].object.lock(); !object || !object->isRegistered())
    {
      release(index);
    }
  }
}

uint32_t ObjectHandles::takeSlot()
{
  // Swept only as the table reaches a threshold, so the cost per acquire stays constant.
  if (s_free.empty() && s_slots.size() >= s_sweepAt)
  {
    sweep();
    s_sweepAt = std::max(firstSweepAt, 2 * (s_slots.size() - s_free.size()));
  }

  if (s_free.empty())
  {
    s_slots.emplace_back();
    return static_cast<uint32_t>(s_slots.size() - 1);
  }

  const uint32_t index = s_free.back();
  s_free.pop_back();
  return index;
}
