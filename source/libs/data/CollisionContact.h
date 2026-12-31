#ifndef COLLISIONCONTACT_H
#define COLLISIONCONTACT_H

#include <glm/vec3.hpp>
#include <vector>

// A solid contact as one of its two objects sees it, in the units scripts use. On the enter, relativeSpeed and impulse
// cover the whole hit, the tick before included if the objects were about to meet on it; on a stay they are this
// tick's.
struct CollisionContact {
  std::vector<glm::vec3> points;      // world units, on the touching surfaces
  glm::vec3 point{ 0 };               // average of points weighted by load, plain average when none carries any
  glm::vec3 normal{ 0 };              // unit, away from the other object, toward this one
  float relativeSpeed = 0.0f;         // m/s closing along the normal before the contact was solved, never negative
  // Newton-seconds the contact gave this object (normal, bounce and friction), the opposite of what it gave the other.
  // A light body that takes only a share of it changes velocity by less.
  glm::vec3 impulse{ 0 };
};

#endif //COLLISIONCONTACT_H
