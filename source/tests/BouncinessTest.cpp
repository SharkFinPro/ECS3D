#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TerrainRestingFixtures.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
  using fixtures::addObject;
  using fixtures::positionOf;
  using fixtures::transformOf;

  constexpr float tick = 1.0f / 50.0f;
  constexpr int ticksPerSecond = 50;
  constexpr float dropHeight = 20.0f;

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;

    // A static box; the default floor's top is the plane y = 0.
    std::shared_ptr<Collider> wall(const glm::vec3& position = { 0, -1, 0 }, const glm::vec3& scale = { 20, 1, 20 })
    {
      return fixtures::addBoxCollider(addObject(scene, "Static", position, scale));
    }

    // Radius 1, so it rests on the default floor with its center at height 1.
    Body ball(const glm::vec3& position, const float bounciness)
    {
      const auto object = addObject(scene, "Ball", position);
      const auto collider = fixtures::addSphereCollider(object, 1.0f);
      collider->setBounciness(bounciness);

      return { object, physicsFixtures::addBody(object, true) };
    }

    // Two units a side.
    Body box(const glm::vec3& position, const float bounciness)
    {
      const auto object = addObject(scene, "Box", position, glm::vec3(1));
      const auto collider = fixtures::addBoxCollider(object);
      collider->setBounciness(bounciness);

      return { object, physicsFixtures::addBody(object, true) };
    }

    void step()
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }

    void run(const int ticks)
    {
      for (int i = 0; i < ticks; ++i)
      {
        step();
      }
    }
  };

  // The height of each apex above the body's resting height, in order.
  template <typename Step>
  std::vector<float> rebounds(const Body& body, Step step, const float restHeight, const size_t count,
                              const int ticks)
  {
    std::vector<float> apexes;
    float previous = positionOf(body.object).y;
    bool rising = false;
    for (int i = 0; i < ticks && apexes.size() < count; ++i)
    {
      step();
      const float height = positionOf(body.object).y;
      if (rising && height < previous)
      {
        apexes.push_back(previous - restHeight);
      }
      // The two ticks either side of an apex can be level with each other.
      if (height != previous)
      {
        rising = height > previous;
      }
      previous = height;
    }

    return apexes;
  }

  std::vector<float> rebounds(World& world, const Body& body, const size_t count)
  {
    return rebounds(body, [&world] { world.step(); }, 1.0f, count, 60 * ticksPerSecond);
  }

  void print(const std::string& what, const std::vector<float>& apexes)
  {
    std::cout << what << " rebounds:";
    for (const float apex : apexes)
    {
      std::cout << ' ' << apex;
    }
    std::cout << '\n';
  }
}

TEST(Bounciness, ABallOrTheFloorUnderItReboundsToTheSquareOfItsBounciness)
{
  for (const bool onFloor : { false, true })
  {
    World world;
    world.wall()->setBounciness(onFloor ? 0.8f : 0.0f);
    const auto ball = world.ball({ 0, 1.0f + dropHeight, 0 }, onFloor ? 0.0f : 0.8f);

    const auto apexes = rebounds(world, ball, 1);
    ASSERT_EQ(apexes.size(), 1u);
    print(onFloor ? "floor 0.8" : "ball 0.8", apexes);
    EXPECT_NEAR(apexes[0], 0.64f * dropHeight, 0.05f * 0.64f * dropHeight);
  }
}

TEST(Bounciness, APerfectBounceNeitherClimbsNorRunsDown)
{
  World world;
  world.wall();
  const auto ball = world.ball({ 0, 1.0f + dropHeight, 0 }, 1.0f);

  const auto apexes = rebounds(world, ball, 10);
  ASSERT_EQ(apexes.size(), 10u);
  print("ball 1.0", apexes);
  for (const float apex : apexes)
  {
    EXPECT_LE(apex, dropHeight + 1e-3f);
    EXPECT_GE(apex, 0.95f * dropHeight);
  }
}

TEST(Bounciness, ZeroStaysDownWhereABouncyBallDoesNot)
{
  World world;
  world.wall();
  const auto dead = world.ball({ -5, 1.0f + dropHeight, 0 }, 0.0f);
  const auto lively = world.ball({ 5, 1.0f + dropHeight, 0 }, 0.8f);

  // Past the first landing at 45 ticks.
  world.run(50);
  float deadHighest = 0.0f;
  float livelyHighest = 0.0f;
  for (int i = 0; i < ticksPerSecond; ++i)
  {
    world.step();
    deadHighest = std::max(deadHighest, positionOf(dead.object).y);
    livelyHighest = std::max(livelyHighest, positionOf(lively.object).y);
  }

  EXPECT_LT(deadHighest, 1.01f);
  EXPECT_GT(livelyHighest, 10.0f);
}

TEST(Bounciness, ABouncyBallComesToRestAndSleeps)
{
  World world;
  world.wall();
  const auto ball = world.ball({ 0, 1.0f + dropHeight, 0 }, 0.8f);

  int ticks = 0;
  while (ticks < 30 * ticksPerSecond && !ball.body->isAsleep())
  {
    world.step();
    ++ticks;
  }

  std::cout << "0.8 asleep after " << static_cast<float>(ticks) * tick << " s\n";
  EXPECT_TRUE(ball.body->isAsleep());
  EXPECT_NEAR(positionOf(ball.object).y, 1.0f, 0.01f);
}

TEST(Bounciness, ABoxLandingFlatRisesWithoutSpin)
{
  World world;
  world.wall();
  const auto box = world.box({ 0, 11.0f, 0 }, 0.5f);

  float fastestSpin = 0.0f;
  const auto apexes = rebounds(box, [&]
  {
    world.step();
    fastestSpin = std::max(fastestSpin, glm::length(box.body->getAngularVelocity()));
  }, 1.0f, 1, 5 * ticksPerSecond);

  ASSERT_EQ(apexes.size(), 1u);
  print("box 0.5", apexes);
  // A quarter of the drop, plus the little it turns back short of the floor.
  EXPECT_NEAR(apexes[0], 2.5f, 0.4f);
  EXPECT_LT(fastestSpin, 0.5f);
  EXPECT_NEAR(positionOf(box.object).x, 0.0f, 0.01f);
  EXPECT_NEAR(positionOf(box.object).z, 0.0f, 0.01f);
}

TEST(Bounciness, ABallBouncesOffAWallSideways)
{
  World world;
  world.wall({ 6, 0, 0 }, { 1, 5, 5 });
  const auto ball = world.ball({ 0, 0, 0 }, 0.8f);
  ball.body->setDoGravity(false);
  ball.body->setVelocity({ 0.4f, 0, 0 });

  world.run(30);

  EXPECT_NEAR(ball.body->getVelocity().x, -0.32f, 1e-3f);
  EXPECT_LT(positionOf(ball.object).x, 4.0f);
}

TEST(Bounciness, ABallBouncesOnTerrain)
{
  terrainResting::World world(terrainResting::flatGround());
  auto ball = terrainResting::addBody(world, terrainResting::Shape::sphere, { 48, 1.0f + dropHeight, 48 }, { 0, 0, 0 },
                                      0.5f);
  ball.object->getComponent<Collider>(ComponentType::collider)->setBounciness(0.8f);

  const auto apexes = rebounds({ ball.object, ball.body }, [&world] { world.tickOnce(); }, 1.0f, 1,
                               5 * ticksPerSecond);

  ASSERT_EQ(apexes.size(), 1u);
  print("terrain 0.8", apexes);
  EXPECT_NEAR(apexes[0], 0.64f * dropHeight, 0.05f * 0.64f * dropHeight);
}

TEST(Bounciness, ABouncyBallOnTerrainReboundsLowerEveryTimeThenSleeps)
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

TEST(Bounciness, AStackSetDownAtRestStandsAndSleeps)
{
  World world;
  world.wall();
  std::vector<Body> stack;
  for (const float height : { 1.0f, 3.0f, 5.0f, 7.0f })
  {
    stack.push_back(world.box({ 0, height, 0 }, 0.5f));
  }

  world.run(5 * ticksPerSecond);

  for (size_t i = 0; i < stack.size(); ++i)
  {
    SCOPED_TRACE(i);
    EXPECT_TRUE(stack[i].body->isAsleep());
    EXPECT_NEAR(positionOf(stack[i].object).y, 1.0f + 2.0f * static_cast<float>(i), 0.02f);
  }
}

TEST(Bounciness, ABounceRaisesAnEnterWithItsImpulseAndLeavesTheBodyFalling)
{
  World world;
  const auto floor = world.wall();
  const auto ball = world.ball({ 0, 1.0f + dropHeight, 0 }, 0.8f);

  for (int i = 0; i < 2 * ticksPerSecond && world.collisions.getCollisionEnters().empty(); ++i)
  {
    world.step();
  }

  ASSERT_EQ(world.collisions.getCollisionEnters().size(), 1u);
  EXPECT_GT(ball.body->getVelocity().y, 0.0f);
  const auto contact = world.collisions.contactOf(world.collisions.getCollisionEnters().front());
  ASSERT_TRUE(contact);
  EXPECT_GT(glm::length(contact->impulse), 1.0f);

  world.step();
  EXPECT_TRUE(ball.body->isFalling());
}

TEST(Bounciness, AFastTiltedBoxDoesNotBounceThroughAThinFloor)
{
  World world;
  world.wall({ 0, -0.1f, 0 }, { 40, 0.1f, 40 });
  const auto box = world.box({ 0, 12.0f, 0 }, 1.0f);
  transformOf(box.object)->setRotation({ 0, 0, 30.0f });
  box.body->setVelocity({ 0, -3.0f, 0 });
  box.body->setFriction(0.0f);

  float lowest = positionOf(box.object).y;
  float highestAfter = 0.0f;
  float fastestTurn = 0.0f;
  for (int i = 0; i < ticksPerSecond; ++i)
  {
    world.step();
    fastestTurn = std::max(fastestTurn, glm::length(glm::radians(box.body->getAngularVelocity())) * tick);
    lowest = std::min(lowest, positionOf(box.object).y);
    highestAfter = box.body->getVelocity().y > 0.0f ? std::max(highestAfter, positionOf(box.object).y) : highestAfter;
  }

  EXPECT_GT(lowest, 0.0f);
  EXPECT_GT(highestAfter, 2.0f);
  // Rotation is not swept, so the levers are drawn in for the larger impulse of a bounce too. With the levers a stop
  // would have, the box turns half a radian a tick.
  std::cout << "tilted box turns " << fastestTurn << " rad a tick\n";
  EXPECT_LT(fastestTurn, 0.35f);
}

TEST(Bounciness, ACueBallHandsItsSpeedDownARowDespiteARoundingOfTheirHeights)
{
  World world;
  world.wall();
  std::vector<Body> row;
  for (const float x : { 0.0f, 2.0f, 4.0f })
  {
    row.push_back(world.ball({ x, 1.0f, 0 }, 1.0f));
    row.back().body->setFriction(0.0f);
  }
  const auto cue = world.ball({ -2.4f, 1.0f + 1e-5f, 0 }, 1.0f);
  cue.body->setFriction(0.0f);
  cue.body->setVelocity({ 0.2f, 0, 0 });

  world.run(10);

  EXPECT_NEAR(row.back().body->getVelocity().x, 0.2f, 0.01f);
  EXPECT_NEAR(cue.body->getVelocity().x, 0.0f, 0.01f);
  EXPECT_NEAR(row[0].body->getVelocity().x, 0.0f, 0.01f);
  EXPECT_NEAR(row[1].body->getVelocity().x, 0.0f, 0.01f);
}

namespace {
  // Kinetic and height energy per unit mass of a ball that does not spin.
  float energyOf(const Body& body)
  {
    const glm::vec3 velocity = body.body->getVelocity() / tick;

    return 0.5f * glm::dot(velocity, velocity) - 9.81f * PhysicsSystem::unitsPerMeter * -positionOf(body.object).y;
  }

  struct Landing {
    float highestAfter = 0.0f;
    // As a share of the energy the drop gave the ball.
    float mostGain = 0.0f;
    std::vector<float> lowest;
    bool woke = false;
  };

  // A 0.8 ball of mass 10 dropped 10 units onto the last of the boxes standing on the default floor.
  Landing landOn(World& world, const std::vector<Body>& supports)
  {
    constexpr float drop = 10.0f;
    const float top = positionOf(supports.back().object).y + 1.0f;
    const auto ball = world.ball({ 0, top + drop + 1.0f, 0 }, 0.8f);
    const auto total = [&]
    {
      float energy = ball.body->getMass() * energyOf(ball);
      for (const auto& support : supports)
      {
        energy += support.body->getMass() * energyOf(support);
      }

      return energy;
    };
    const float start = total();
    const float dropEnergy = ball.body->getMass() * 9.81f * PhysicsSystem::unitsPerMeter * drop;

    Landing landing;
    landing.lowest.assign(supports.size(), 100.0f);
    bool bounced = false;
    for (int i = 0; i < ticksPerSecond * 3 / 2; ++i)
    {
      world.step();
      landing.woke = landing.woke || !supports.front().body->isAsleep();
      bounced = bounced || ball.body->getVelocity().y > 0.0f;
      if (bounced)
      {
        landing.highestAfter = std::max(landing.highestAfter, positionOf(ball.object).y - top - 1.0f);
      }
      for (size_t n = 0; n < supports.size(); ++n)
      {
        landing.lowest[n] = std::min(landing.lowest[n], positionOf(supports[n].object).y);
      }
      landing.mostGain = std::max(landing.mostGain, (total() - start) / dropEnergy);
    }

    return landing;
  }

  void expectReboundWithoutSinking(const char* what, const Landing& landing)
  {
    std::cout << what << ": rebound " << landing.highestAfter << ", energy gain " << landing.mostGain << '\n';
    EXPECT_GT(landing.highestAfter, 3.0f);
    EXPECT_LT(landing.highestAfter, 10.0f);
    // The tick's gravity not yet moved by shows as a few percent of the drop.
    EXPECT_LT(landing.mostGain, 0.05f);
    for (size_t i = 0; i < landing.lowest.size(); ++i)
    {
      EXPECT_GT(landing.lowest[i], 1.0f + 2.0f * static_cast<float>(i) - 0.05f) << i;
    }
  }
}

TEST(Bounciness, ABallReboundsOffARestingBoxOfAnyMass)
{
  for (const float mass : { 1.0f, 10.0f, 100.0f })
  {
    SCOPED_TRACE(mass);
    World world;
    world.wall();
    const auto box = world.box({ 0, 1.0f, 0 }, 0.0f);
    box.body->setMass(mass);
    world.run(10);

    expectReboundWithoutSinking("on a box", landOn(world, { box }));
  }
}

TEST(Bounciness, ABallReboundsOffAStandingStackAndWakesASleeper)
{
  for (const int count : { 3, 1 })
  {
    SCOPED_TRACE(count);
    World world;
    world.wall();
    std::vector<Body> stack;
    for (int i = 0; i < count; ++i)
    {
      stack.push_back(world.box({ 0, 1.0f + 2.0f * static_cast<float>(i), 0 }, 0.0f));
    }

    // The single box has had time to sleep.
    const bool sleeper = count == 1;
    world.run(sleeper ? 3 * ticksPerSecond : 10);
    ASSERT_EQ(stack.front().body->isAsleep(), sleeper);

    const auto landing = landOn(world, stack);
    expectReboundWithoutSinking(sleeper ? "on a sleeper" : "on a stack", landing);
    EXPECT_TRUE(landing.woke);
  }
}

TEST(Bounciness, ATumblingBoxGainsNoEnergyFromItsBounces)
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

TEST(Bounciness, AFastBallStaysBetweenTwoThinWallsCloserThanATicksTravel)
{
  for (const bool gravity : { false, true })
  {
    SCOPED_TRACE(gravity);
    World world;
    world.wall()->setBounciness(1.0f);
    // Inner faces at x = -2 and 2, so the ball's center has 2 units to cross and travels 3 a tick.
    for (const float x : { -2.1f, 2.1f })
    {
      world.wall({ x, 4, 0 }, { 0.1f, 4, 4 });
    }
    const auto ball = world.ball({ 0, 4.0f, 0 }, 1.0f);
    ball.body->setDoGravity(gravity);
    ball.body->setVelocity({ 3.0f, 0, 0 });

    for (int i = 0; i < 5 * ticksPerSecond; ++i)
    {
      world.step();
      ASSERT_LT(std::abs(positionOf(ball.object).x), 2.0f) << i;
    }
  }
}
