#ifndef SCENEQUERYTYPES_H
#define SCENEQUERYTYPES_H

#include <glm/vec3.hpp>
#include <uuid.h>
#include <cstdint>

// A shape a scene query casts or tests, in world units.
struct QueryShape {
  enum class Kind : uint8_t { sphere, box, capsule };

  Kind kind = Kind::sphere;
  glm::vec3 center{ 0 };
  glm::vec3 rotation{ 0 };     // Euler degrees, RotationConvention.h; box and capsule
  glm::vec3 halfExtents{ 0 };  // box, along its local axes
  float radius = 0.0f;         // sphere and capsule
  // Capsule: half the total height along local y, caps included, as CapsuleCollider's height. At or below the radius
  // it is a sphere.
  float halfHeight = 0.0f;
};

struct QueryFilter {
  uint32_t layerMask = 0xFFFFFFFFu;
  uuids::uuid ignoreObject;  // nil = none
  bool includeTriggers = false;
};

struct QueryHit {
  uuids::uuid object;
  glm::vec3 point{ 0 };   // on the surface that was hit
  glm::vec3 normal{ 0 };  // unit, against the ray or cast
  float distance = 0.0f;  // how far the ray or shape went
};

#endif //SCENEQUERYTYPES_H
