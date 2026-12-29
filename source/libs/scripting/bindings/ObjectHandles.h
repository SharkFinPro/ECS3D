#ifndef OBJECTHANDLES_H
#define OBJECTHANDLES_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include <uuid.h>

class Object;

// The handles script wrappers hold in place of a uuid: a slot index plus that slot's generation, so resolving one
// costs no parse and no lookup, and a reused slot refuses the handles given out before. 0 is never valid.
class ObjectHandles {
public:
  // The same handle for the same object; 0 when the bindings' manager has no object with that uuid.
  [[nodiscard]] static uint64_t acquire(const char* uuid);

  // Null unless the object is alive, still registered with the manager the bindings point at, and still has the
  // uuid the handle was acquired under.
  [[nodiscard]] static std::shared_ptr<Object> resolve(uint64_t handle);

  // Slots in use or free; bounded by about twice the most objects held at once.
  [[nodiscard]] static std::size_t slotCount();

private:
  struct Slot {
    std::weak_ptr<Object> object;
    // Only the key into s_slotByObject, which may outlive the object.
    const Object* key = nullptr;
    uuids::uuid uuid;
    uint32_t generation = 1;
  };

  static constexpr std::size_t firstSweepAt = 64;

  static std::vector<Slot> s_slots;
  static std::vector<uint32_t> s_free;
  static std::unordered_map<const Object*, uint32_t> s_slotByObject;
  static std::size_t s_sweepAt;

  static void release(uint32_t index);

  // Releases every slot whose object has left its scene.
  static void sweep();

  [[nodiscard]] static uint32_t takeSlot();
};

#endif //OBJECTHANDLES_H
