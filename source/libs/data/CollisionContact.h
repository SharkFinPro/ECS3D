#ifndef COLLISIONCONTACT_H
#define COLLISIONCONTACT_H

#include <glm/vec3.hpp>
#include <vector>

// What a solid contact did to one of its two objects this tick, in the units scripts use.
struct CollisionContact {
  std::vector<glm::vec3> points;      // world units, on the touching surfaces
  glm::vec3 point{ 0 };               // average of points weighted by load, plain average when none carries any
  glm::vec3 normal{ 0 };              // unit, away from the other object, toward this one
  float relativeSpeed = 0.0f;         // m/s closing along the normal before the contact was solved, never negative
  glm::vec3 impulse{ 0 };             // newton-seconds this tick on this object: normal + friction
};

#endif //COLLISIONCONTACT_H
