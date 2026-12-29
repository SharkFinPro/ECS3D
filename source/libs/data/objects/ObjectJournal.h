#ifndef OBJECTJOURNAL_H
#define OBJECTJOURNAL_H

#include <cstddef>
#include <cstdint>
#include <vector>

class Object;

// Process-wide ring of the objects that changed in a way a spatial cache must see: a transform or collider shape
// written, a transform or collider added or removed, or the object joining or leaving a manager's object list. An
// entry names that object alone, not the descendants it carries. The pointers are identities: a reader must not
// dereference one it does not know to be alive (ObjectIndex::findPlaced tells).
namespace objectJournal {
  inline constexpr uint64_t capacity = 1u << 16u;

  // A null object is ignored. Safe to call from several threads; reading must not overlap a write.
  void note(const Object* object);

  // The number of notes so far.
  [[nodiscard]] uint64_t position();

  // Appends the objects noted since position() returned since. False when some were already overwritten.
  [[nodiscard]] bool collectSince(uint64_t since, std::vector<const Object*>& out);
}

#endif //OBJECTJOURNAL_H
