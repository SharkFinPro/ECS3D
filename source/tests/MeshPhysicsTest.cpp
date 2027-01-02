#include <gtest/gtest.h>

#include "MeshWorld.h"
#include "CollisionSystem.h"
#include "MeshPhysicsFixtures.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <utility>
#include <vector>

namespace {
  using namespace meshWorld;
  using namespace meshPhysicsFixtures;
  using fixtures::addObject;
  using fixtures::transformOf;
  using physicsFixtures::addBody;

  // The same ground with a small triangle one unit down, far off to one side.
  Geometry withPit(Geometry geometry)
  {
    const auto first = static_cast<uint32_t>(geometry.positions.size());
    geometry.positions.insert(geometry.positions.end(), { { 10, -1, 0 }, { 10, -1, 1 }, { 11, -1, 0 } });
    geometry.indices.insert(geometry.indices.end(), { first, first + 1, first + 2 });

    return geometry;
  }
}

TEST(MeshPhysics, ABallRollsDownAValleyAndStaysInIt)
{
  Geometry valley;
  valley.quad({ -10, 3, -5 }, { -10, 3, 5 }, { 0, 0, 5 }, { 0, 0, -5 });
  valley.quad({ 0, 0, -5 }, { 0, 0, 5 }, { 10, 3, 5 }, { 10, 3, -5 });
  World world(valley);
  const auto ball = world.add(Shape::sphere, { -4, 1.9f, 0 });

  float lowest = 10.0f;
  float furthest = -10.0f;
  for (int i = 0; i < 20 * ticksPerSecond; ++i)
  {
    world.step();
    lowest = std::min(lowest, ball.position().y);
    furthest = std::max(furthest, ball.position().x);
  }

  EXPECT_GT(furthest, 1.0f);
  EXPECT_GT(lowest, 0.45f);
  EXPECT_LT(std::abs(ball.position().x), 4.0f);
}

TEST(MeshPhysics, ABallRollsOverAStepsEdge)
{
  Geometry step;
  step.quad({ -10, 0, -5 }, { -10, 0, 5 }, { 0, 0, 5 }, { 0, 0, -5 });
  step.quad({ 0, 0, -5 }, { 0, 0, 5 }, { 0, -3, 5 }, { 0, -3, -5 });
  step.quad({ 0, -3, -5 }, { 0, -3, 5 }, { 10, -3, 5 }, { 10, -3, -5 });
  World world(step);
  const auto ball = world.add(Shape::sphere, { -2, 0.5f, 0 });
  world.run(5);
  ball.body->setVelocity({ 0.08f, 0, 0 });

  float previous = ball.position().x;
  for (int i = 0; i < 3 * ticksPerSecond; ++i)
  {
    world.step();
    ASSERT_GT(ball.position().x, previous - 1e-3f) << i;
    previous = ball.position().x;
  }

  EXPECT_GT(ball.position().x, 1.0f);
  EXPECT_NEAR(ball.position().y, -2.5f, 0.05f);
}

TEST(MeshPhysics, EveryShapeRestsAndSleepsOnAMesh)
{
  World world(ground(16));
  std::vector<Body> bodies;
  for (const Shape shape : allShapes)
  {
    bodies.push_back(world.add(shape, { -5.0f + 2.5f * static_cast<float>(bodies.size()), 2.0f, 0.3f }));
  }

  world.run(5 * ticksPerSecond);

  for (size_t i = 0; i < bodies.size(); ++i)
  {
    EXPECT_TRUE(bodies[i].body->isAsleep()) << nameOf(allShapes[i]);
    EXPECT_NEAR(bodies[i].position().y, restingHeight(allShapes[i]), 0.03f) << nameOf(allShapes[i]);
  }
}

TEST(MeshPhysics, AStackOfFourStandsOnAMesh)
{
  World world(ground(8));
  std::vector<Body> boxes;
  for (int i = 0; i < 4; ++i)
  {
    boxes.push_back(world.add(Shape::box, { 0.2f, 0.5f + static_cast<float>(i), 0.1f }));
  }

  world.run(6 * ticksPerSecond);

  for (size_t i = 0; i < boxes.size(); ++i)
  {
    EXPECT_NEAR(boxes[i].position().y, 0.5f + static_cast<float>(i), 0.05f) << i;
    EXPECT_NEAR(boxes[i].position().x, 0.2f, 0.05f) << i;
    EXPECT_TRUE(boxes[i].body->isAsleep()) << i;
  }
}

TEST(MeshPhysics, ATurnedStretchedAndMirroredMeshHoldsABodyWhereItIsDrawn)
{
  World world(ground(8));
  const auto transform = transformOf(world.floor);
  transform->setScale({ -2, 1, 0.5f });
  transform->setRotation({ 0, 37, 0 });
  transform->setPosition({ 0, 3, 0 });
  const auto box = world.add(Shape::box, { 0.3f, 4.5f, 0.2f });

  world.run(4 * ticksPerSecond);

  EXPECT_NEAR(box.position().y, 3.5f, 0.03f);
  EXPECT_NEAR(box.position().x, 0.3f, 0.05f);
}

TEST(MeshPhysics, AFastBodyOfEachShapeStopsAtAWallOneTriangleThick)
{
  for (const Shape shape : allShapes)
  {
    for (const float speed : { 1.3f, 7.0f, 40.0f })
    {
      World world(wall());
      const auto body = world.add(shape, { -30.0f, 0.3f, 0.2f });
      body.body->setDoGravity(false);
      body.body->setVelocity({ speed, 0, 0 });

      for (int i = 0; i < 2 * ticksPerSecond; ++i)
      {
        world.step();
        ASSERT_LT(body.position().x, -0.2f) << nameOf(shape) << " " << speed << " " << i;
      }
    }
  }
}

// A speed given to a resting body has not been swept by any solve, and the mesh's bounds hold the body.
TEST(MeshPhysics, ASpeedGivenToARestingBodyIsTestedAgainstTheFacesNotTheBounds)
{
  Geometry yard;
  yard.quad({ -20, 0, -5 }, { -20, 0, 5 }, { 20, 0, 5 }, { 20, 0, -5 });
  yard.quad({ 5, 0, -5 }, { 5, 0, 5 }, { 5, 4, 5 }, { 5, 4, -5 });
  const auto movedBy = [&yard](const float speed)
  {
    World world(yard);
    const auto ball = world.add(Shape::sphere, { 0, 0.5f, 0 });
    world.run(ticksPerSecond);
    const float from = ball.position().x;
    ball.body->setVelocity({ speed, 0, 0 });
    PhysicsSystem::fixedUpdate(*world.scene.objectManager, tick);

    return ball.position().x - from;
  };

  EXPECT_NEAR(movedBy(1.0f), 1.0f, 0.02f);
  EXPECT_LT(movedBy(40.0f), 4.6f);
}

TEST(MeshPhysics, ASunkenBodysContactIsReportedOnTheMesh)
{
  World world(ground(4));
  const auto ball = world.add(Shape::sphere, { 0.2f, 0.3f, 0.3f });
  ball.body->setDoGravity(false);

  world.step();
  ASSERT_EQ(world.collisions.getCollisionEnters().size(), 1u);
  const auto contact = world.collisions.contactOf(world.collisions.getCollisionEnters().front());

  ASSERT_TRUE(contact.has_value());
  EXPECT_NEAR(contact->point.y, 0.0f, 0.01f);
}

TEST(MeshPhysics, ABodySunkIntoACornerIsLiftedOutOfBothFaces)
{
  Geometry corner;
  corner.quad({ -20, 0, -5 }, { -20, 0, 5 }, { 5, 0, 5 }, { 5, 0, -5 });
  corner.quad({ 5, 0, -5 }, { 5, 0, 5 }, { 5, 4, 5 }, { 5, 4, -5 });
  World world(corner);
  const auto ball = world.add(Shape::sphere, { 4.7f, 0.3f, 0 });
  ball.body->setDoGravity(false);

  world.step();

  EXPECT_NEAR(ball.position().x, 4.5f, 0.03f);
  EXPECT_NEAR(ball.position().y, 0.5f, 0.03f);
}

// Levers are drawn in against a static box, so that a fast corner hit turns less; a mesh keeps them, as terrain does.
TEST(MeshPhysics, ACornerHitOnAMeshTurnsABoxByItsWholeArm)
{
  const auto spinAfterHit = [](World world)
  {
    const auto box = world.add(Shape::box, { -3.0f, 0.3f, 0.2f });
    transformOf(box.object)->setRotation({ 0, 0, 30 });
    box.body->setDoGravity(false);
    box.body->setVelocity({ 2, 0, 0 });
    world.step();

    return glm::length(box.body->getAngularVelocity());
  };

  World onABox;
  onABox.floor = addObject(onABox.scene, "Wall", { 1, 0, 0 }, { 1, 20, 20 });
  fixtures::addBoxCollider(onABox.floor);

  const float onMesh = spinAfterHit(World(wall()));
  EXPECT_GT(onMesh, 1.5f * spinAfterHit(std::move(onABox)));
}

TEST(MeshPhysics, ABodyBehindAFaceIsNotPushed)
{
  World world(ground(4));
  const auto ball = world.add(Shape::sphere, { 0, -0.2f, 0 });

  world.run(ticksPerSecond);

  EXPECT_LT(ball.position().y, -1.0f);
}

TEST(MeshPhysics, AChangedMeshWakesWhatRestsOnIt)
{
  const auto restedOn = [](const auto& change, const char* what)
  {
    World world(withPit(ground(4)));
    const auto box = world.add(Shape::box, { 0, 0.5f, 0 });
    world.run(3 * ticksPerSecond);
    ASSERT_TRUE(box.body->isAsleep()) << what;

    change(world);
    world.step();

    EXPECT_FALSE(box.body->isAsleep()) << what;
  };

  restedOn([](World& world)
  {
    // The pit already reaches further down, so the bounds stay as they were.
    Geometry lower = withPit(ground(4));
    lower.positions[12].y = -0.5f;
    EXPECT_TRUE(world.mesh->setMesh(lower.positions, lower.indices));
  }, "a moved vertex inside the same bounds");
  restedOn([](World& world)
  {
    // A quarter turn of a square grid leaves its bounds as they were.
    transformOf(world.floor)->setRotation({ 0, 90, 0 });
  }, "a turn");
  restedOn([](World& world) { world.mesh->setLayer(3); }, "a layer");
}

TEST(MeshPhysics, AScriptHearsTheContactOnTheMesh)
{
  World world(ground(4));
  const auto ball = world.add(Shape::sphere, { 0.2f, 1.2f, 0.3f });

  for (int i = 0; i < ticksPerSecond && world.collisions.getCollisionEnters().empty(); ++i)
  {
    world.step();
  }
  ASSERT_EQ(world.collisions.getCollisionEnters().size(), 1u);
  const auto pair = world.collisions.getCollisionEnters().front();
  const auto contact = world.collisions.contactOf(pair);

  ASSERT_TRUE(contact.has_value());
  EXPECT_NEAR(std::abs(contact->normal.y), 1.0f, 1e-3f);
  ASSERT_FALSE(contact->points.empty());
  EXPECT_NEAR(contact->point.y, 0.0f, 0.02f);
  EXPECT_GT(contact->relativeSpeed, 0.0f);
}

TEST(MeshPhysics, ATriggerOverAMeshRaisesAPairAndPushesNothing)
{
  World world(ground(4));
  const auto ball = world.add(Shape::sphere, { 0, 0.3f, 0 });
  ball.body->setDoGravity(false);
  ball.collider->setIsTrigger(true);

  world.step();

  EXPECT_EQ(world.collisions.getCollisionEnters().size(), 1u);
  EXPECT_EQ(ball.position(), glm::vec3(0, 0.3f, 0));
}
