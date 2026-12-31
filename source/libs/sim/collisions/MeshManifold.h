#ifndef MESHMANIFOLD_H
#define MESHMANIFOLD_H

#include "MeshTouch.h"
#include <objects/components/collisions/TriangleTree.h>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <vector>

class Collider;

// The touches of a static mesh's faces made into the contacts a body is solved with. Not part of the narrow phase's
// interface.
namespace collisions {
  struct Contact;
}

namespace collisions::detail {
  // Of planes alike in direction and depth the first stays, so copies of a face cost one.
  void keepPlane(const Query& query, std::size_t index);

  // One push for one overlap: drops each touch whose face another's plane already keeps off the body. Shallow ones
  // answer for deep ones first, as out through the near side of a solid. Then a deep one may answer for one that
  // leans off its face's normal, as the last stretch of a rim does for the vertex before it. Each is held only to
  // a bounded number of planes, so the work grows with the touches and not with their square.
  void dropImplied(const Query& query);

  // A gap longer than the tick's move cannot be closed, whatever turns the body. The nearest one within the margin
  // stays, for a body that is at rest.
  void dropUnreachable(const Query& query);

  // The planes that reach furthest, one for each direction, as tests of the mesh's own space.
  void raiseBarriers(Scratch& scratch, const glm::mat4& matrix);

  // Whether all of the local box lies behind one of the barriers, with all it holds.
  [[nodiscard]] bool isBehind(const Scratch& scratch, const TriangleBox& box);

  [[nodiscard]] std::vector<Contact> contactsOf(Scratch& scratch, const glm::vec3& sweep, Collider& collider);

  [[nodiscard]] bool isTouching(const Scratch& scratch);
}

#endif //MESHMANIFOLD_H
