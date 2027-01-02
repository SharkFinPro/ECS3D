#include <gtest/gtest.h>

#include "BouncinessFixtures.h"
#include "TerrainRestingFixtures.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <string>

namespace {
  using namespace bouncinessFixtures;
  using fixtures::positionOf;
  using fixtures::transformOf;
}

TEST(BouncinessLong, ABouncyBallOnTerrainReboundsLowerEveryTimeThenSleeps)
{
  for (const float bounciness : { 0.3f, 0.8f, 0.9f })
  {
    SCOPED_TRACE(bounciness);
    terrainResting::World world(terrainResting::flatGround());
    auto ball = terrainResting::addBody(world, terrainResting::Shape::sphere, { 48, 1.0f + dropHeight, 48 },
                                        { 0, 0, 0 }, 0.5f);
    ball.object->getComponent<Collider>(ComponentType::collider)->setBounciness(bounciness);

    int ticks = 0;
    const auto apexes = rebounds({ ball.object, ball.body }, [&]
    {
      world.tickOnce();
      ++ticks;
    }, 1.0f, 100, 30 * ticksPerSecond);

    print("terrain " + std::to_string(bounciness), apexes);
    ASSERT_FALSE(apexes.empty());
    EXPECT_GT(apexes.front(), 0.9f * bounciness * bounciness * dropHeight);
    float previous = dropHeight;
    for (const float apex : apexes)
    {
      ASSERT_LT(apex, previous);
      previous = apex;
    }
    EXPECT_TRUE(ball.body->isAsleep());
    EXPECT_NEAR(positionOf(ball.object).y, 1.0f, 0.02f);
  }
}

TEST(BouncinessLong, ATumblingBoxGainsNoEnergyFromItsBounces)
{
  // Of this energy, per unit mass: a cube of half size 1 has two thirds of its mass as inertia about every axis.
  const auto energyOfBox = [](const Body& box)
  {
    const glm::vec3 velocity = box.body->getVelocity() / tick;
    const glm::vec3 spin = glm::radians(box.body->getAngularVelocity());

    return 0.5f * glm::dot(velocity, velocity) + glm::dot(spin, spin) / 3.0f +
           9.81f * PhysicsSystem::unitsPerMeter * positionOf(box.object).y;
  };

  for (const float tilt : { 13.0f, 39.0f, 65.0f })
  {
    for (const float roll : { 17.0f, 34.0f, 68.0f })
    {
      for (const float height : { 4.0f, 10.0f, 25.0f })
      {
        for (const float spin : { 0.0f, 200.0f, 600.0f })
        {
          SCOPED_TRACE(testing::Message() << tilt << ' ' << roll << ' ' << height << ' ' << spin);
          World world;
          world.wall({ 0, -1, 0 }, { 500, 1, 500 });
          const auto box = world.box({ 0, height, 0 }, 1.0f);
          box.body->setFriction(0.6f);
          transformOf(box.object)->setRotation({ tilt, 0, roll });
          box.body->setAngularVelocity({ spin, 0, 0.5f * spin });

          const float start = energyOfBox(box);
          float most = start;
          for (int i = 0; i < 5 * ticksPerSecond; ++i)
          {
            world.step();
            most = std::max(most, energyOfBox(box));
          }

          // The tick's gravity not yet moved by shows as a few percent.
          ASSERT_LT(most, 1.08f * start);
        }
      }
    }
  }
}
