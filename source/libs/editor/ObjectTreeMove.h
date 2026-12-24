#ifndef OBJECTTREEMOVE_H
#define OBJECTTREEMOVE_H

#include "ObjectTreeOrder.h"
#include "Selection.h"
#include <Replication.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <unordered_set>
#include <vector>
#include <uuid.h>

// What a drag in the object tree moves, where it may be dropped, and the sceneEdit a drop sends. A null parent
// is the scene root.
namespace objectTreeMove {
  using Objects = std::vector<std::shared_ptr<Object>>;

  // Depth-first in authored order. Not descending into a target leaves its descendants inside it.
  inline void appendMoved(const Objects& siblings, const std::unordered_set<uuids::uuid>& targets, Objects& out)
  {
    for (const auto& object : siblings)
    {
      if (targets.contains(object->getUUID()))
      {
        out.push_back(object);
      }
      else
      {
        appendMoved(object->getChildren(), targets, out);
      }
    }
  }

  // The objects a drag of `dragged` moves, in scene order.
  [[nodiscard]] inline Objects movedObjects(const EditorSelection& selection, const ObjectManager& objectManager,
                                            const uuids::uuid& dragged)
  {
    const auto targets = objectTreeOrder::actionTargets(selection, dragged);
    Objects moved;
    appendMoved(objectManager.getObjects(), { targets.begin(), targets.end() }, moved);
    return moved;
  }

  // False when parent is a moved object or inside one, which would cycle the graph.
  [[nodiscard]] inline bool accepts(const Objects& moved, const std::shared_ptr<Object>& parent)
  {
    return !parent || std::ranges::none_of(moved, [&parent](const std::shared_ptr<Object>& object) {
      return object == parent || object->isAncestorOf(parent);
    });
  }

  // The first object at or after index that stays put, or null when there is none.
  [[nodiscard]] inline std::shared_ptr<Object> anchorAt(const Objects& siblings, const Objects& moved,
                                                        const std::size_t index)
  {
    for (std::size_t i = index; i < siblings.size(); ++i)
    {
      if (std::ranges::find(moved, siblings[i]) == moved.end())
      {
        return siblings[i];
      }
    }

    return nullptr;
  }

  // reorderObject ops that gather `moved` into one block before the first unmoved sibling at or after `index`.
  // Each op's index is read against `siblings` as the ops before it leave it, without the object itself.
  [[nodiscard]] inline std::vector<nlohmann::json> gatherOps(Objects siblings, const Objects& moved,
                                                             const std::shared_ptr<Object>& parent,
                                                             const std::size_t index)
  {
    const Objects before = siblings;
    const auto anchor = anchorAt(siblings, moved, index);
    const auto parentUUID = parent ? std::optional(parent->getUUID()) : std::nullopt;

    std::vector<nlohmann::json> ops;
    std::shared_ptr<Object> previous;
    for (const auto& object : moved)
    {
      const auto current = std::ranges::find(siblings, object);
      const bool held = current != siblings.end();
      const auto oldSlot = current - siblings.begin();
      if (held)
      {
        siblings.erase(current);
      }

      // A null anchor is found at end(), which appends.
      const auto slot = previous ? std::ranges::find(siblings, previous) + 1 : std::ranges::find(siblings, anchor);
      const auto newSlot = slot - siblings.begin();
      siblings.insert(slot, object);
      previous = object;

      if (!held || newSlot != oldSlot)
      {
        ops.push_back(replication::buildReorderObject(object->getUUID(), parentUUID ? &*parentUUID : nullptr,
                                                      static_cast<std::size_t>(newSlot)));
      }
    }

    // Several moves can cancel out, such as two neighbors dropped where they already are.
    if (siblings == before)
    {
      ops.clear();
    }

    return ops;
  }

  // The drop between two rows: index is the slot of the insertion line in parent's list as it stands.
  // nullopt when the drop is refused or would change nothing.
  [[nodiscard]] inline std::optional<nlohmann::json> moveBetween(const ObjectManager& objectManager,
                                                                 const Objects& moved,
                                                                 const std::shared_ptr<Object>& parent,
                                                                 const std::size_t index)
  {
    if (!accepts(moved, parent))
    {
      return std::nullopt;
    }

    const auto ops = gatherOps(parent ? parent->getChildren() : objectManager.getObjects(), moved, parent, index);
    if (ops.empty())
    {
      return std::nullopt;
    }

    return ops.size() == 1 ? ops.front() : replication::buildBatch(ops);
  }

  // The drop onto a row or the empty area: the moved objects become parent's last children. A single object
  // that already is a child of parent stays where it is.
  [[nodiscard]] inline std::optional<nlohmann::json> moveOnto(const ObjectManager& objectManager,
                                                              const Objects& moved,
                                                              const std::shared_ptr<Object>& parent)
  {
    if (moved.size() != 1)
    {
      const auto& siblings = parent ? parent->getChildren() : objectManager.getObjects();
      return moveBetween(objectManager, moved, parent, siblings.size());
    }

    const auto& object = moved.front();
    if (!accepts(moved, parent) || object->getParent() == parent)
    {
      return std::nullopt;
    }

    const auto parentUUID = parent ? std::optional(parent->getUUID()) : std::nullopt;
    return replication::buildReparentObject(object->getUUID(), parentUUID ? &*parentUUID : nullptr);
  }
}

#endif //OBJECTTREEMOVE_H
