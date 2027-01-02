#include <gtest/gtest.h>

#include "HingeJointFixtures.h"
#include "PhysicsCombinationFixtures.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

// How features that reach the solver by different routes behave together.
namespace {
  using fixtures::addObject;
  using fixtures::transformOf;
  using namespace hingeFixtures;
  using namespace physicsCombinationFixtures;

  // Its top is at y = 0.5.
  Part platformIn(World& world, const glm::vec3& unitsPerSecond)
  {
    auto part = world.box("Platform", { 0, 0, 0 }, { 60, 0.5f, 8 }, 10.0f);
    part.body->setKinematic(true);
    part.body->setVelocity(unitsPerSecond * tick);

    return part;
  }

  struct Bounce {
    // Vertical speeds against the platform's, the tick before the ball turned and the tick it did.
    float approach = 0.0f;
    float leave = 0.0f;
    // The highest the ball then rose over the platform's top.
    float highest = 0.0f;
  };

  std::optional<Bounce> dropOnto(World& world, const Part& ball, const Part& platform)
  {
    Bounce bounce;
    for (int i = 0; i < 3 * ticksPerSecond; ++i)
    {
      world.step();
      const float against = ball.speed().y - platform.speed().y;
      if (bounce.approach > 5.0f && against > 0.0f)
      {
        bounce.leave = against;
        for (int n = 0; n < ticksPerSecond; ++n)
        {
          world.step();
          bounce.highest = std::max(bounce.highest, ball.position().y - platform.position().y - 1.0f);
        }

        return bounce;
      }
      bounce.approach = -against;
    }

    return std::nullopt;
  }
}

TEST(PhysicsCombination, ABouncyBallReboundsOffAMovingPlatformAtItsShareOfTheSpeedBetweenThem)
{
  for (const glm::vec3 velocity : { glm::vec3(0, 4, 0), glm::vec3(0, -4, 0), glm::vec3(15, 0, 0) })
  {
    for (const float friction : { 0.0f, 0.5f })
    {
      SCOPED_TRACE(testing::Message() << velocity.x << ' ' << velocity.y << ' ' << friction);
      World world(false);
      const auto platform = platformIn(world, velocity);
      const auto ball = world.wheel("Ball", { 0, 6, 0 }, 2.0f);
      colliderOf(ball)->setBounciness(0.8f);
      ball.body->setFriction(friction);
      platform.body->setFriction(friction);

      const auto bounce = dropOnto(world, ball, platform);

      ASSERT_TRUE(bounce);
      EXPECT_NEAR(bounce->leave, 0.8f * bounce->approach, 0.05f * bounce->approach);
      // Friction brings the ball no further than to the platform's speed.
      EXPECT_LE(std::fabs(ball.speed().x), std::fabs(velocity.x) + 0.1f);
      EXPECT_FALSE(platform.body->isBouncedBack());
      EXPECT_GT(bounce->highest, 1.0f);
    }
  }
}

TEST(PhysicsCombination, ASidewaysPlatformCarriesTheBallItBouncesWithoutTakingItsBounce)
{
  // Fast enough that the speed friction gives outweighs what the bounce loses.
  World world(false);
  const auto platform = platformIn(world, { 40, 0, 0 });
  const auto ball = world.wheel("Ball", { 0, 3, 0 }, 2.0f);
  colliderOf(ball)->setBounciness(0.8f);
  ball.body->setFriction(2.0f);
  platform.body->setFriction(2.0f);

  const auto bounce = dropOnto(world, ball, platform);

  ASSERT_TRUE(bounce);
  EXPECT_NEAR(bounce->leave, 0.8f * bounce->approach, 0.05f * bounce->approach);
  EXPECT_GT(ball.speed().x, 5.0f);
}

// A surface the ball only touches is not what its bounce is measured against.
TEST(PhysicsCombination, ABouncyBallBouncesOffTheFloorTheSameBesideAKinematicBodyItOnlyTouches)
{
  for (const bool spinning : { false, true })
  {
    SCOPED_TRACE(spinning);
    World world;
    const glm::vec3 position(-0.99f, 0.501f, 0);
    const auto beside = spinning ? world.wheel("Beside", position, 2.0f)
                                 : world.box("Beside", position, { 0.5f, 2, 2 }, 2.0f);
    beside.body->setKinematic(true);
    beside.body->setFriction(0.0f);
    if (spinning)
    {
      beside.body->setAngularVelocity({ 0, 0, -180 });
    }
    else
    {
      beside.body->setVelocity(glm::vec3(0, -8, 0) * tick);
    }
    // The step records what the solve is to see before the ball arrives.
    world.step();

    // Slow enough beside the spinner to still touch it where the bounce is solved.
    const float speed = spinning ? 5.0f : 10.0f;
    const auto ball = world.wheel("Ball", { 0, 0.501f, 0 }, 2.0f);
    colliderOf(ball)->setBounciness(1.0f);
    ball.body->setFriction(0.0f);
    ball.body->setVelocity(glm::vec3(0, -speed, 0) * tick);

    world.step();

    EXPECT_NEAR(ball.speed().y, speed, 0.1f * speed);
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

TEST(PhysicsCombination, ATumblingBouncyCubeGainsNoEnergyAgainstTheKinematicFloorCarryingIt)
{
  const glm::vec3 carried(12, 0, 0);
  for (const auto& tumble : tumbles)
  {
    SCOPED_TRACE(testing::Message() << tumble.tilt << ' ' << tumble.roll << ' ' << tumble.height << ' ' << tumble.spin);
    World world(false);
    const auto platform = world.box("Platform", { 0, -1, 0 }, { 500, 1, 500 }, 10.0f);
    platform.body->setKinematic(true);
    platform.body->setVelocity(carried * tick);
    platform.body->setFriction(0.6f);
    const auto box = world.box("Box", { 0, tumble.height, 0 }, glm::vec3(1), 2.0f);
    colliderOf(box)->setBounciness(1.0f);
    box.body->setFriction(0.6f);
    transformOf(box.object)->setRotation({ tumble.tilt, 0, tumble.roll });
    box.body->setAngularVelocity({ tumble.spin, 0.3f * tumble.spin, 0.5f * tumble.spin });

    const float start = energyOf(box, carried);
    float most = start;
    for (int i = 0; i < 5 * ticksPerSecond; ++i)
    {
      world.step();
      most = std::max(most, energyOf(box, carried));
    }

    EXPECT_LT((most - start) / start, 0.08f);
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
