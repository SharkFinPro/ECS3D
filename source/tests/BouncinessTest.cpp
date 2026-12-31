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
    std::shared_ptr<Collider> collider;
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

      return { object, physicsFixtures::addBody(object, true), collider };
    }

    // Two units a side.
    Body box(const glm::vec3& position, const float bounciness)
    {
      const auto object = addObject(scene, "Box", position, glm::vec3(1));
      const auto collider = fixtures::addBoxCollider(object);
      collider->setBounciness(bounciness);

      return { object, physicsFixtures::addBody(object, true), collider };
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

  const auto apexes = rebounds({ ball.object, ball.body, nullptr }, [&world] { world.tickOnce(); }, 1.0f, 1,
                               5 * ticksPerSecond);

  ASSERT_EQ(apexes.size(), 1u);
  print("terrain 0.8", apexes);
  EXPECT_NEAR(apexes[0], 0.64f * dropHeight, 0.05f * 0.64f * dropHeight);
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
