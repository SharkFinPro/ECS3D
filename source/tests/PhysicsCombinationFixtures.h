#ifndef PHYSICSCOMBINATIONFIXTURES_H
#define PHYSICSCOMBINATIONFIXTURES_H

#include "CenterOfMass.h"
#include "HingeJointFixtures.h"
#include "PhysicsSystem.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <memory>

namespace physicsCombinationFixtures {
  using fixtures::addObject;
  using fixtures::transformOf;
  using namespace hingeFixtures;

  inline std::shared_ptr<Collider> colliderOf(const Part& part)
  {
    return part.object->getComponent<Collider>(ComponentType::collider);
  }

  // Kinetic and height energy per unit mass, about the center of mass.
  inline float energyOf(const Part& part, const glm::vec3& surface = glm::vec3(0))
  {
    const auto transform = transformOf(part.object);
    const glm::vec3 velocity = part.speed() - surface;
    const glm::vec3 spin = glm::radians(part.body->getAngularVelocity());
    float rotational = 0.0f;
    if (auto inverse = PhysicsSystem::worldInverseInertia(*part.body, *transform))
    {
      for (int axis = 0; axis < 3; ++axis)
      {
        if (!((*inverse)[axis][axis] > 0.0f))
        {
          (*inverse)[axis][axis] = 1.0f;
        }
      }
      rotational = 0.5f * glm::dot(spin, glm::inverse(*inverse) * spin);
    }

    return 0.5f * glm::dot(velocity, velocity) + rotational +
           9.81f * PhysicsSystem::unitsPerMeter * centerOfMass::worldOf(*part.body, *transform).y;
  }

  struct Tumble {
    float tilt;
    float roll;
    float height;
    float spin;
  };

  inline constexpr Tumble tumbles[] = { { 13, 17, 4, 600 },  { 13, 68, 10, 200 }, { 39, 34, 10, 600 }, { 39, 68, 25, 0 },
                                          { 65, 17, 25, 600 }, { 65, 34, 4, 200 },  { 39, 17, 4, 600 },  { 65, 68, 10, 600 } };

  // The most a perfectly bouncy, rough cube's energy rose over what it was let go with, as a share of it.
  template <typename Setup>
  float mostEnergyGained(const Tumble& tumble, const Setup& setup)
  {
    World world(false);
    fixtures::addBoxCollider(addObject(world.scene, "Floor", { 0, -1, 0 }, { 500, 1, 500 }));
    const auto box = world.box("Box", { 0, tumble.height, 0 }, glm::vec3(1), 2.0f);
    colliderOf(box)->setBounciness(1.0f);
    box.body->setFriction(0.6f);
    transformOf(box.object)->setRotation({ tumble.tilt, 0, tumble.roll });
    box.body->setAngularVelocity({ tumble.spin, 0.3f * tumble.spin, 0.5f * tumble.spin });
    setup(box);

    const float start = energyOf(box);
    float most = start;
    for (int i = 0; i < 5 * ticksPerSecond; ++i)
    {
      world.step();
      most = std::max(most, energyOf(box));
    }

    return (most - start) / start;
  }
}

#endif //PHYSICSCOMBINATIONFIXTURES_H
