#ifndef COLLIDERPLACEMENT_H
#define COLLIDERPLACEMENT_H

#include "../Transform.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

// A collider's offset is local to its object: it turns and scales with it, as a hinge anchor does. A zero offset
// returns early so an un-offset collider pays for none of the parent-chain walks.
[[nodiscard]] inline glm::vec3 colliderWorldOffset(const Transform& transform, const glm::vec3& offset)
{
  if (offset == glm::vec3(0.0f))
  {
    return glm::vec3(0.0f);
  }

  return transform.getOrientation() * (transform.getScale() * offset);
}

[[nodiscard]] inline glm::vec3 colliderWorldCenter(const Transform& transform, const glm::vec3& offset)
{
  const glm::vec3 position = transform.getPosition();

  if (offset == glm::vec3(0.0f))
  {
    return position;
  }

  return position + colliderWorldOffset(transform, offset);
}

#endif //COLLIDERPLACEMENT_H
