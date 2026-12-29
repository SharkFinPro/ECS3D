#ifndef COLLIDERBOUNDS_H
#define COLLIDERBOUNDS_H

#include "BoundsTree.h"
#include <glm/mat4x4.hpp>
#include <optional>

class BoxCollider;
class Object;

// The box's world matrix, built the same way BoxCollider::generateTransformedMesh does, mapping the unit box
// [-1,1]^3 into world space. Throws when the owner has no Transform.
[[nodiscard]] glm::mat4 boxWorldMatrix(BoxCollider& box);

// A world box holding all the object's collider can answer a query with, from the live data the exact tests
// use. Empty when no sound box exists (terrain, a flat, open or unplaceable shape): every query has to try those.
[[nodiscard]] std::optional<Bounds> queryBounds(const Object& object);

#endif //COLLIDERBOUNDS_H
