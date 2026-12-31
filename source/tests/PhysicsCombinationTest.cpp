#include <gtest/gtest.h>

#include "CenterOfMass.h"
#include "HingeJointFixtures.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <memory>

// How features that reach the solver by different routes behave together.
namespace {
  using fixtures::addObject;
  using fixtures::transformOf;
  using namespace hingeFixtures;

  std::shared_ptr<Collider> colliderOf(const Part& part)
  {
    return part.object->getComponent<Collider>(ComponentType::collider);
  }

  // Kinetic and height energy per unit mass, about the center of mass.
  float energyOf(const Part& part)
  {
    const auto transform = transformOf(part.object);
    const glm::vec3 velocity = part.speed();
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

  constexpr Tumble tumbles[] = { { 13, 17, 4, 600 },  { 13, 68, 10, 200 }, { 39, 34, 10, 600 }, { 39, 68, 25, 0 },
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

TEST(PhysicsCombination, ATumblingBouncyCubeGainsNoEnergyWithAnyAxisLocked)
{
  struct Locks {
    std::uint8_t movement;
    std::uint8_t rotation;
  };

  for (const Locks locks : { Locks{ axisLock::x, 0 }, Locks{ axisLock::z, 0 },
                             Locks{ axisLock::x | axisLock::z, 0 }, Locks{ 0, axisLock::x }, Locks{ 0, axisLock::y },
                             Locks{ 0, axisLock::z }, Locks{ 0, axisLock::x | axisLock::z },
                             Locks{ 0, axisLock::all }, Locks{ axisLock::x, axisLock::y } })
  {
    for (const auto& tumble : tumbles)
    {
      SCOPED_TRACE(testing::Message() << int(locks.movement) << ' ' << int(locks.rotation) << ' ' << tumble.tilt << ' '
                                      << tumble.roll << ' ' << tumble.height << ' ' << tumble.spin);
      const float gain = mostEnergyGained(tumble, [&locks](const Part& box)
      {
        box.body->setLockedMovement(locks.movement);
        box.body->setLockedRotation(locks.rotation);
      });

      // The tick's gravity not yet moved by shows as a few percent.
      EXPECT_LT(gain, 0.08f);
    }
  }
}

TEST(PhysicsCombination, ABouncyBodyWithItsCenterOfMassOffItsMiddleGainsNoEnergy)
{
  for (const glm::vec3 offset : { glm::vec3(0.6f, 0, 0), glm::vec3(0, 0.8f, 0), glm::vec3(-0.5f, -0.5f, 0.5f) })
  {
    for (const auto& tumble : tumbles)
    {
      SCOPED_TRACE(testing::Message() << offset.x << ' ' << offset.y << ' ' << offset.z << ' ' << tumble.tilt << ' '
                                      << tumble.roll << ' ' << tumble.height << ' ' << tumble.spin);
      const float gain =
        mostEnergyGained(tumble, [&offset](const Part& box) { box.body->setCenterOfMass(offset); });

      EXPECT_LT(gain, 0.08f);
    }
  }
}

TEST(PhysicsCombination, ABallLockedAlongYBouncesOffASlopeAtItsShareOfTheSpeedItStruckWith)
{
  World world(false);
  const auto slope = addObject(world.scene, "Slope", { 3, 0, 0 }, { 1, 10, 10 });
  transformOf(slope)->setRotation({ 0, 0, 45 });
  fixtures::addBoxCollider(slope);
  const auto ball = world.wheel("Ball", { -6, 0, 0 }, 2.0f);
  colliderOf(ball)->setBounciness(0.8f);
  ball.body->setLockedMovement(axisLock::y);
  ball.body->setLinearDamping(0.0f);
  ball.body->setFriction(0.0f);
  ball.body->setVelocity({ 10.0f * tick, 0, 0 });

  for (int i = 0; i < 2 * ticksPerSecond && ball.speed().x > 0.0f; ++i)
  {
    world.step();
  }

  EXPECT_NEAR(ball.speed().x, -8.0f, 0.2f);
}
