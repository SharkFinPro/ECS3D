#ifndef OBJECTJOURNAL_H
#define OBJECTJOURNAL_H

#include <cstddef>
#include <cstdint>
#include <vector>

class Object;

// Process-wide rings of the objects that changed, one per topic. An entry names that object alone, not the descendants
// it carries. The pointers are identities: a reader must not dereference one it does not know to be alive
// (ObjectIndex::findPlaced tells).
namespace objectJournal {
  enum class Topic : uint8_t {
    // What a spatial cache must see: a transform or collider shape written, a transform or collider added or removed,
    // or the object joining or leaving a manager's object list.
    space,
    // What only drawing sees: a ModelRenderer value or a collider's render flag written. It does not concern
    // descendants, and is apart so that animating a material does not make spatial queries refit.
    look
  };

  inline constexpr uint64_t capacity = 1u << 16u;

  // Keeps this thread's notes out of the journal while it lives, for writes to an object no manager will ever hold.
  class Silence {
  public:
    Silence();
    ~Silence();

    Silence(const Silence&) = delete;
    Silence& operator=(const Silence&) = delete;
  };

  // A null object is ignored. Safe to call from several threads; reading must not overlap a write.
  void note(const Object* object, Topic topic = Topic::space);

  // The number of notes so far.
  [[nodiscard]] uint64_t position(Topic topic = Topic::space);

  // Appends the objects noted since position() returned since. False when some were already overwritten.
  [[nodiscard]] bool collectSince(uint64_t since, std::vector<const Object*>& out, Topic topic = Topic::space);
}

#endif //OBJECTJOURNAL_H
