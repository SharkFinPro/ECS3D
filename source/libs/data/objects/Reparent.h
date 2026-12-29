#ifndef REPARENT_H
#define REPARENT_H

#include <Protocol.h>
#include <cstddef>
#include <memory>
#include <vector>
#include <uuid.h>

class Object;

// Ancestors above object (a root has 0).
[[nodiscard]] std::size_t ancestorDepth(const std::shared_ptr<Object>& object);

// Levels below object (a leaf has 0).
[[nodiscard]] std::size_t subtreeHeight(const std::shared_ptr<Object>& object);

// False when parent (null = scene root) is object or inside it, or the move would pass maxObjectDepth.
[[nodiscard]] bool canMoveUnder(const std::shared_ptr<Object>& object, const std::shared_ptr<Object>& parent);

// The moves scripts made since they were last replicated.
struct ScriptMoves {
  // In the order a view must apply them: each move, preceded by the spawns made before it.
  std::vector<net::Message> messages;
  // Every object those spawn messages carry, and the roots among them.
  std::vector<uuids::uuid> spawned;
  std::vector<uuids::uuid> spawnedRoots;
  // Each moved object once.
  std::vector<uuids::uuid> moved;
};

#endif //REPARENT_H
