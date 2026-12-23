#ifndef UNSWEPTMOTION_H
#define UNSWEPTMOTION_H

#include <glm/vec3.hpp>

class ObjectManager;
class RigidBody;

// Whether body, moved by displacement without the contact solve having swept it, could end up in or through
// something: the move is longer than the smallest half extent of one of its colliders, and along it one of them
// goes into a collider of another body or a static one, not just along it. Others count as standing still, and
// nothing is turned.
[[nodiscard]] bool unsweptMoveMeets(const ObjectManager& objectManager, const RigidBody& body,
                                    const glm::vec3& displacement);

#endif //UNSWEPTMOTION_H
