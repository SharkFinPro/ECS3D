#ifndef OBJECTICON_H
#define OBJECTICON_H

#include "GuiComponents.h"

class Object;

// The glyph standing for an object in the tree and the inspector, chosen by its components.
[[nodiscard]] gc::SecIcon iconForObject(const Object& object);

#endif //OBJECTICON_H
