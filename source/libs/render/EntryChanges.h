#ifndef ENTRYCHANGES_H
#define ENTRYCHANGES_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class Object;
class ObjectManager;
class RenderSceneCache;

// Names the entries of a RenderSceneCache that changed since the last collect, from objectJournal.
class EntryChanges {
public:
  // Call after renderScene.refresh. False when every entry has to be redone: the cache was rebuilt since, a journal
  // overflowed, or so much changed that naming entries costs more than redoing all.
  [[nodiscard]] bool collect(const ObjectManager& objectManager, const RenderSceneCache& renderScene);

  // Indices into renderScene.entries(), in no promised order, each once.
  [[nodiscard]] std::span<const uint32_t> changed() const { return m_changed; }

private:
  // Reads both journals up to now into m_space and m_look. False when there is more than maxNotes or some is lost.
  [[nodiscard]] bool readNotes(std::size_t maxNotes);

  // A transform carries the descendants with it, so these are marked too.
  [[nodiscard]] bool markMoved(const ObjectManager& objectManager, const RenderSceneCache& renderScene,
                               std::size_t maxMarked);

  [[nodiscard]] bool markRestyled(const ObjectManager& objectManager, const RenderSceneCache& renderScene,
                                  std::size_t maxMarked);

  // False when this collect had marked the entry already.
  bool mark(uint32_t index);

  uint64_t m_spacePosition = 0;
  uint64_t m_lookPosition = 0;
  std::optional<uint64_t> m_rebuildCount;

  std::vector<uint32_t> m_changed;

  // By entry, the collect that last marked it, so nothing is cleared between frames.
  std::vector<uint32_t> m_marks;
  uint32_t m_epoch = 0;

  std::vector<const Object*> m_space;
  std::vector<const Object*> m_look;
  std::vector<const Object*> m_stack;
};

#endif //ENTRYCHANGES_H
