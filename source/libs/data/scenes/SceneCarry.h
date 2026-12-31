#ifndef SCENECARRY_H
#define SCENECARRY_H

#include <memory>
#include <unordered_set>
#include <vector>
#include <uuid.h>

class Object;
class ObjectManager;

// Moving live objects from one scene to another: the same instances, with their live component values.

// What travels with the roots: they and everything below them, leaving out what is marked for deletion. A marked root
// takes nothing with it.
[[nodiscard]] std::unordered_set<uuids::uuid> subtreeUUIDs(const ObjectManager& objects,
                                                           const std::vector<uuids::uuid>& roots);

// Takes the named objects out of `from` with their subtrees, each moved to the root where it is in the world. Applies
// the pending additions and deletions first. Unknown objects, repeats and objects below another named one are skipped.
[[nodiscard]] std::vector<std::shared_ptr<Object>> takeCarriedObjects(ObjectManager& from,
                                                                      const std::vector<uuids::uuid>& uuids);

// Adds what takeCarriedObjects returned to `to`. An object already there under the uuid of a carried one is removed
// with its subtree first.
void placeCarriedObjects(ObjectManager& to, const std::vector<std::shared_ptr<Object>>& carried);

#endif //SCENECARRY_H
