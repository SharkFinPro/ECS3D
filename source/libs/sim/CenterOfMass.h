#ifndef CENTEROFMASS_H
#define CENTEROFMASS_H

#include <objects/components/RigidBody.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/ColliderPlacement.h>
#include <glm/vec3.hpp>

// A rigid body turns about its center of mass, not its transform's position. Its velocity is the center's, and
// lever arms and inertia are measured from it.
namespace centerOfMass {
  [[nodiscard]] inline glm::vec3 worldOf(const RigidBody& body, const Transform& transform)
  {
    return colliderWorldCenter(transform, body.getCenterOfMass());
  }

  // Runs turn, which rotates the transform, then moves it so the center of mass stays where it was.
  template<typename Turn>
  void turnAbout(const RigidBody& body, Transform& transform, const Turn& turn)
  {
    const auto before = colliderWorldOffset(transform, body.getCenterOfMass());
    turn();
    const auto shift = before - colliderWorldOffset(transform, body.getCenterOfMass());
    // A centered body is left exactly as the turn wrote it.
    if (shift != glm::vec3(0))
    {
      transform.moveWorld(shift);
    }
  }
}

#endif //CENTEROFMASS_H
