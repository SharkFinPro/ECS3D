#ifndef COLLIDERPLACEMENT_H
#define COLLIDERPLACEMENT_H

#include "../RotationConvention.h"
#include "../Transform.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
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

// The world Euler angles of a collider turned by rotation on top of its object.
[[nodiscard]] inline glm::vec3 colliderWorldRotation(const Transform& transform, const glm::vec3& rotation)
{
  if (!transform.hasParentTransform())
  {
    return rotation + transform.getRotation();
  }

  return quatToEulerDegrees(transform.getOrientation() * eulerDegreesToQuat(rotation));
}

// The map from a mesh collider's local space to the world, under its offset position, rotation and scale.
[[nodiscard]] inline glm::mat4 colliderWorldMatrix(const Transform& transform, const glm::vec3& position,
                                                   const glm::vec3& rotation, const glm::vec3& scale)
{
  glm::mat4 rotationMatrix;
  if (!transform.hasParentTransform())
  {
    // The same additive Euler sum colliderWorldRotation reports, which the narrow phase and queries rebuild.
    const auto sum = transform.getRotation() + rotation;
    rotationMatrix = glm::rotate(glm::mat4(1.0f), glm::radians(sum.z), {0, 0, 1})
      * glm::rotate(glm::mat4(1.0f), glm::radians(sum.y), {0, 1, 0})
      * glm::rotate(glm::mat4(1.0f), glm::radians(sum.x), {1, 0, 0});
  }
  else
  {
    rotationMatrix = glm::mat4_cast(transform.getOrientation() * eulerDegreesToQuat(rotation));
  }

  return glm::translate(glm::mat4(1.0f), colliderWorldCenter(transform, position))
    * rotationMatrix
    * glm::scale(glm::mat4(1.0f), transform.getScale() * scale);
}

#endif //COLLIDERPLACEMENT_H
