#ifndef EDITDEPENDENCIES_H
#define EDITDEPENDENCIES_H

#include <string>
#include <uuid.h>
#include <vector>

class ObjectManager;

namespace edits {

class EditCommand;

// One thing a command touches: a part (facet) of the object, asset, scene or terrain named by uuid.
// EditCommand::targets() lists them, and EditHistory uses them to tell which entries depend on a refused one.
struct EditTarget {
  uuids::uuid uuid;
  std::string facet;
};

// Same uuid, and either side creates or removes it, or both name the same facet. A reference (a parent, a
// source) only depends on the thing existing, so two references never overlap.
[[nodiscard]] bool targetsOverlap(const EditTarget& first, const EditTarget& second);

// Appends an existence target for everything now inside an object the entry creates: undoing the creation
// removes all of it.
void addLiveDescendants(std::vector<EditTarget>& targets, const std::vector<EditCommand>& entry,
                        const ObjectManager& objectManager);

}

#endif //EDITDEPENDENCIES_H
