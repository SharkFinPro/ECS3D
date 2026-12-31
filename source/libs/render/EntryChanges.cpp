#include "EntryChanges.h"
#include "RenderSceneCache.h"
#include <objects/Object.h>
#include <objects/ObjectIndex.h>
#include <objects/ObjectJournal.h>
#include <objects/ObjectManager.h>
#include <algorithm>

namespace {
  // Past these shares of the scene, plus a floor for small ones, redoing every entry is as cheap as naming them.
  constexpr std::size_t entriesPerNote = 2;
  constexpr std::size_t entriesPerMarked = 4;
  constexpr std::size_t smallSceneAllowance = 64;

  // None for an object the cache does not hold yet, whose list order means nothing so far.
  [[nodiscard]] std::optional<uint32_t> entryOf(const Object& object, const RenderSceneCache& renderScene)
  {
    const auto index = renderScene.indexOf(object.getListOrder());

    return index && renderScene.entries()[*index].object == &object ? index : std::nullopt;
  }
}

bool EntryChanges::collect(const ObjectManager& objectManager, const RenderSceneCache& renderScene)
{
  const std::size_t count = renderScene.entries().size();
  const bool rebuilt = m_rebuildCount != renderScene.rebuildCount();
  m_rebuildCount = renderScene.rebuildCount();

  m_changed.clear();

  // Read even after a rebuild, so that the positions move past what that frame's redo covers.
  if (!readNotes(count / entriesPerNote + smallSceneAllowance) || rebuilt)
  {
    m_marks.assign(count, 0);
    return false;
  }

  if (++m_epoch == 0)
  {
    std::ranges::fill(m_marks, 0u);
    m_epoch = 1;
  }

  const std::size_t maxMarked = count / entriesPerMarked + smallSceneAllowance;

  // Moves first, so that an entry a look note marked does not stop the walk of its subtree.
  return markMoved(objectManager, renderScene, maxMarked) && markRestyled(objectManager, renderScene, maxMarked);
}

bool EntryChanges::readNotes(const std::size_t maxNotes)
{
  using objectJournal::Topic;

  const uint64_t spaceSince = m_spacePosition;
  const uint64_t lookSince = m_lookPosition;
  m_spacePosition = objectJournal::position(Topic::space);
  m_lookPosition = objectJournal::position(Topic::look);

  m_space.clear();
  m_look.clear();

  return (m_spacePosition - spaceSince) + (m_lookPosition - lookSince) <= maxNotes &&
         objectJournal::collectSince(spaceSince, m_space, Topic::space) &&
         objectJournal::collectSince(lookSince, m_look, Topic::look);
}

bool EntryChanges::markMoved(const ObjectManager& objectManager, const RenderSceneCache& renderScene,
                             const std::size_t maxMarked)
{
  for (const auto* noted : m_space)
  {
    // A noted object may be dead or another manager's; only a placed one is safe to read.
    const auto placed = objectManager.getIndex().findPlaced(noted);

    if (!placed)
    {
      continue;
    }

    m_stack.assign(1, placed->object);

    while (!m_stack.empty())
    {
      const auto* object = m_stack.back();
      m_stack.pop_back();

      // A marked entry's subtree was walked when it was marked.
      if (const auto index = entryOf(*object, renderScene); index && !mark(*index))
      {
        continue;
      }

      if (m_changed.size() > maxMarked)
      {
        return false;
      }

      for (const auto& child : object->getChildren())
      {
        m_stack.push_back(child.get());
      }
    }
  }

  return true;
}

bool EntryChanges::markRestyled(const ObjectManager& objectManager, const RenderSceneCache& renderScene,
                                const std::size_t maxMarked)
{
  for (const auto* noted : m_look)
  {
    const auto placed = objectManager.getIndex().findPlaced(noted);

    if (!placed)
    {
      continue;
    }

    if (const auto index = entryOf(*placed->object, renderScene))
    {
      mark(*index);
    }
  }

  return m_changed.size() <= maxMarked;
}

bool EntryChanges::mark(const uint32_t index)
{
  if (m_marks[index] == m_epoch)
  {
    return false;
  }

  m_marks[index] = m_epoch;
  m_changed.push_back(index);

  return true;
}
