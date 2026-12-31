#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "UnsweptMotion.h"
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
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {
  using fixtures::addObject;
  using fixtures::transformOf;
  using physicsFixtures::addBody;

  constexpr float tick = 1.0f / 50.0f;
  constexpr int ticksPerSecond = 50;

  enum class Shape { sphere, box, capsule, cylinder, hull };
  constexpr std::array<Shape, 5> allShapes{ Shape::sphere, Shape::box, Shape::capsule, Shape::cylinder, Shape::hull };

  const char* nameOf(const Shape shape)
  {
    constexpr std::array<const char*, 5> names{ "sphere", "box", "capsule", "cylinder", "hull" };

    return names[static_cast<size_t>(shape)];
  }

  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    void quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d)
    {
      const auto first = static_cast<uint32_t>(positions.size());
      positions.insert(positions.end(), { a, b, c, d });
      indices.insert(indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
    }
  };

  void addGridTriangles(Geometry& geometry, const uint32_t cells)
  {
    for (uint32_t z = 0; z < cells; ++z)
    {
      for (uint32_t x = 0; x < cells; ++x)
      {
        const uint32_t i = z * (cells + 1) + x;
        const uint32_t next = i + cells + 1;
        geometry.indices.insert(geometry.indices.end(), { i, next, i + 1, i + 1, next, next + 1 });
      }
    }
  }

  // A floor of cells * cells unit quads centered on the origin, its inner vertices moved about in x and z, and in y
  // by up to bump.
  Geometry ground(const uint32_t cells, const float bump = 0.0f)
  {
    // std's distributions differ between standard libraries.
    std::mt19937 engine(11);
    const auto jitter = [&engine]
    {
      return -0.3f + 0.6f * static_cast<float>(engine() % 100000u) / 100000.0f;
    };
    const float half = static_cast<float>(cells) * 0.5f;

    Geometry geometry;
    for (uint32_t z = 0; z <= cells; ++z)
    {
      for (uint32_t x = 0; x <= cells; ++x)
      {
        const bool inner = x > 0 && x < cells && z > 0 && z < cells;
        const float dx = inner ? jitter() : 0.0f;
        const float dz = inner ? jitter() : 0.0f;
        const float dy = inner ? jitter() * bump / 0.3f : 0.0f;
        geometry.positions.emplace_back(static_cast<float>(x) - half + dx, dy, static_cast<float>(z) - half + dz);
      }
    }
    addGridTriangles(geometry, cells);

    return geometry;
  }

  // The same ground with a small triangle one unit down, far off to one side.
  Geometry withPit(Geometry geometry)
  {
    const auto first = static_cast<uint32_t>(geometry.positions.size());
    geometry.positions.insert(geometry.positions.end(), { { 10, -1, 0 }, { 10, -1, 1 }, { 11, -1, 0 } });
    geometry.indices.insert(geometry.indices.end(), { first, first + 1, first + 2 });

    return geometry;
  }

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<Collider> collider;

    [[nodiscard]] glm::vec3 position() const
    {
      return transformOf(object)->getPosition();
    }
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    std::shared_ptr<Object> floor;
    std::shared_ptr<StaticMeshCollider> mesh;

    World() = default;

    explicit World(const Geometry& geometry)
    {
      floor = addObject(scene, "Ground");
      mesh = std::make_shared<StaticMeshCollider>();
      floor->addComponent(mesh);
      EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
    }

    // The box floor the mesh floors are held to: its top is the plane y = 0.
    static World onABox(const float halfWidth)
    {
      World world;
      world.floor = addObject(world.scene, "Floor", { 0, -1, 0 }, { halfWidth, 1, halfWidth });
      fixtures::addBoxCollider(world.floor);

      return world;
    }

    // Every shape is one unit across and rests with its center at restingHeight above a flat floor.
    Body add(const Shape shape, const glm::vec3& at)
    {
      const auto object = addObject(scene, nameOf(shape), at, glm::vec3(shape == Shape::box ||
                                                                         shape == Shape::hull ? 0.5f : 1.0f));
      std::shared_ptr<Collider> collider;
      switch (shape)
      {
        case Shape::sphere:
          collider = fixtures::addSphereCollider(object, 0.5f);
          break;
        case Shape::box:
          collider = fixtures::addBoxCollider(object);
          break;
        case Shape::capsule:
          collider = fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
          break;
        case Shape::cylinder:
          collider = fixtures::addCylinderCollider(object, 0.5f, 1.0f);
          break;
        case Shape::hull:
          collider = std::make_shared<ConvexMeshCollider>();
          object->addComponent(collider);
          break;
      }

      return { object, addBody(object, true), collider };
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

  float restingHeight(const Shape shape)
  {
    return shape == Shape::capsule ? 1.0f : 0.5f;
  }

  struct Ride {
    float heightOff = 0.0f;
    float verticalSpeed = 0.0f;
    glm::vec3 end{ 0 };
  };

  // Sets a body resting on the floor moving, and records how far it leaves its resting height.
  Ride ride(World& world, const Shape shape, const glm::vec3& velocity)
  {
    // A capsule lies down, since upright it topples and where it ends up is chance.
    const float height = shape == Shape::capsule ? 0.5f : restingHeight(shape);
    const auto body = world.add(shape, { 0, height, 0 });
    if (shape == Shape::capsule)
    {
      transformOf(body.object)->setRotation({ 0, 0, 90 });
    }
    world.run(ticksPerSecond / 2);
    body.body->setVelocity(velocity);

    Ride result;
    for (int i = 0; i < 2 * ticksPerSecond && glm::length(glm::vec2(body.position().x, body.position().z)) < 9.0f; ++i)
    {
      world.step();
      result.heightOff = std::max(result.heightOff, std::abs(body.position().y - height));
      result.verticalSpeed = std::max(result.verticalSpeed, std::abs(body.body->getVelocity().y));
    }
    result.end = body.position();

    return result;
  }

  void expectAsSmoothAsABox(const Shape shape, const glm::vec3& velocity)
  {
    World mesh(ground(23));
    World box = World::onABox(11.5f);
    const Ride onMesh = ride(mesh, shape, velocity);
    const Ride onBox = ride(box, shape, velocity);
    const std::string what = std::string(nameOf(shape)) + " " + std::to_string(velocity.x) + " " +
                             std::to_string(velocity.z);

    EXPECT_LE(onMesh.heightOff, onBox.heightOff + 2e-3f) << what;
    EXPECT_LE(onMesh.verticalSpeed, onBox.verticalSpeed + 2e-3f) << what;
    EXPECT_NEAR(onMesh.end.x, onBox.end.x, 0.15f) << what;
    EXPECT_NEAR(onMesh.end.z, onBox.end.z, 0.15f) << what;
  }

  // A wall in the x = 0 plane facing -x, one triangle thick.
  Geometry wall()
  {
    Geometry geometry;
    geometry.quad({ 0, -20, -20 }, { 0, -20, 20 }, { 0, 20, 20 }, { 0, 20, -20 });

    return geometry;
  }
}

TEST(MeshPhysics, ABallRollsOverAThousandTrianglesAsOverABox)
{
  ASSERT_GT(ground(23).indices.size() / 3, 1000u);

  for (const glm::vec3 direction : { glm::vec3(1, 0, 0), glm::vec3(0, 0, -1), glm::vec3(0.8f, 0, 0.6f),
                                     glm::vec3(-0.6f, 0, -0.8f), glm::vec3(0.7071f, 0, 0.7071f) })
  {
    expectAsSmoothAsABox(Shape::sphere, direction * 0.05f);
    expectAsSmoothAsABox(Shape::sphere, direction * 0.4f);
  }
}

TEST(MeshPhysics, EveryShapeSlidesOverTheSameFloorWithoutACatch)
{
  for (const Shape shape : { Shape::box, Shape::capsule, Shape::cylinder, Shape::hull })
  {
    for (const glm::vec3 direction : { glm::vec3(1, 0, 0), glm::vec3(0.8f, 0, 0.6f) })
    {
      expectAsSmoothAsABox(shape, direction * 0.2f);
    }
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

TEST(MeshPhysics, AFastTiltedBodyDoesNotTurnThroughAThinWall)
{
  for (const Shape shape : { Shape::box, Shape::capsule, Shape::cylinder, Shape::hull })
  {
    for (const float tilt : { 10.0f, 30.0f, 44.0f, 70.0f })
    {
      for (const float speed : { 1.3f, 7.0f, 40.0f })
      {
        World world(wall());
        const auto body = world.add(shape, { -30.0f, 0.3f, 0.2f });
        transformOf(body.object)->setRotation({ tilt * 0.3f, tilt, tilt * 0.7f });
        body.body->setDoGravity(false);
        body.body->setVelocity({ speed, 0, 0 });

        for (int i = 0; i < 4 * ticksPerSecond; ++i)
        {
          world.step();
          ASSERT_LT(body.position().x, 0.0f) << nameOf(shape) << " " << tilt << " " << speed << " " << i;
        }
      }
    }
  }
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

TEST(MeshPhysics, ATickIsTheSameOnOneThreadAsOnMany)
{
  const auto run = [](const bool serial)
  {
    World world(ground(16, 0.4f));
    std::vector<Body> bodies;
    for (int i = 0; i < 20; ++i)
    {
      bodies.push_back(world.add(allShapes[static_cast<size_t>(i) % allShapes.size()],
                                 { -4.0f + 2.0f * static_cast<float>(i % 5), 2.0f + 0.3f * static_cast<float>(i),
                                   -3.0f + 2.0f * static_cast<float>(i / 5) }));
    }

    if (serial)
    {
      // Inside a parallel region the engine's own are nested, which is off, so each runs on one thread.
#pragma omp parallel num_threads(2) default(shared)
      {
#pragma omp single
        world.run(2 * ticksPerSecond);
      }
    }
    else
    {
      world.run(2 * ticksPerSecond);
    }

    std::vector<glm::vec3> ends;
    for (const auto& body : bodies)
    {
      ends.push_back(body.position());
    }

    return ends;
  };

  const auto serial = run(true);
  const auto parallel = run(false);

  for (size_t i = 0; i < serial.size(); ++i)
  {
    EXPECT_EQ(serial[i], parallel[i]) << i;
  }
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

TEST(MeshPhysics, DISABLED_TimesTwoHundredBodiesOnAHundredThousandTriangles)
{
  const auto timed = [](World& world, const char* what)
  {
    std::vector<Body> bodies;
    for (int i = 0; i < 200; ++i)
    {
      bodies.push_back(world.add(allShapes[static_cast<size_t>(i) % allShapes.size()],
                                 { -40.0f + 4.0f * static_cast<float>(i % 20), 2.0f,
                                   -20.0f + 4.0f * static_cast<float>(i / 20) }));
    }

    const auto measure = [&](const int ticks, const bool stir)
    {
      double total = 0.0;
      for (int i = 0; i < ticks; ++i)
      {
        if (stir && i % 25 == 0)
        {
          for (size_t b = 0; b < bodies.size(); ++b)
          {
            bodies[b].body->setVelocity({ b % 2 == 0 ? 0.05f : -0.05f, 0, b % 3 == 0 ? 0.04f : -0.04f });
          }
        }
        const auto start = std::chrono::steady_clock::now();
        world.collisions.fixedUpdate(*world.scene.objectManager, tick);
        total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        PhysicsSystem::fixedUpdate(*world.scene.objectManager, tick);
      }

      return total / ticks;
    };

    world.run(ticksPerSecond);
    const double awake = measure(200, true);
    world.run(8 * ticksPerSecond);
    const auto asleep = std::ranges::count_if(bodies, [](const Body& body) { return body.body->isAsleep(); });
    std::printf("%s: %.3f ms a tick of collision awake, %.3f ms with %d of 200 asleep\n", what, awake,
                measure(100, false), static_cast<int>(asleep));
  };

  ASSERT_GT(ground(224).indices.size() / 3, 100000u);
  World bumpy(ground(224, 0.25f));
  timed(bumpy, "bumpy mesh");
  World flat(ground(224));
  timed(flat, "flat mesh");
  World box = World::onABox(112.0f);
  timed(box, "box");
}

namespace {
  // A closed box mesh from low to high, facing out.
  void addBlock(Geometry& geometry, const glm::vec3& low, const glm::vec3& high)
  {
    const glm::vec3 a(low.x, high.y, low.z);
    const glm::vec3 b(low.x, high.y, high.z);
    const glm::vec3 c(high.x, high.y, high.z);
    const glm::vec3 d(high.x, high.y, low.z);
    const glm::vec3 e(low.x, low.y, low.z);
    const glm::vec3 f(low.x, low.y, high.z);
    const glm::vec3 g(high.x, low.y, high.z);
    const glm::vec3 h(high.x, low.y, low.z);
    geometry.quad(a, b, c, d);
    geometry.quad(e, h, g, f);
    geometry.quad(h, d, c, g);
    geometry.quad(e, f, b, a);
    geometry.quad(f, g, c, b);
    geometry.quad(e, a, d, h);
  }

  // Ground surfaces whose sides and steps a body's face reaches far behind.
  Geometry awkward(const std::string& kind)
  {
    Geometry geometry;
    if (kind == "trench")
    {
      geometry.quad({ -5, 0, -5 }, { -5, 0, 5 }, { -0.5f, 0, 5 }, { -0.5f, 0, -5 });
      geometry.quad({ -0.5f, 0, -5 }, { -0.5f, 0, 5 }, { -0.499f, -2, 5 }, { -0.499f, -2, -5 });
      geometry.quad({ -0.499f, -2, -5 }, { -0.499f, -2, 5 }, { 0.499f, -2, 5 }, { 0.499f, -2, -5 });
      geometry.quad({ 0.499f, -2, -5 }, { 0.499f, -2, 5 }, { 0.5f, 0, 5 }, { 0.5f, 0, -5 });
      geometry.quad({ 0.5f, 0, -5 }, { 0.5f, 0, 5 }, { 5, 0, 5 }, { 5, 0, -5 });
    }
    else if (kind == "pedestal")
    {
      addBlock(geometry, { -0.2f, -1, -0.2f }, { 0.2f, 0, 0.2f });
    }
    else if (kind == "stairs")
    {
      addBlock(geometry, { -3, -1, -2 }, { 0, 0, 2 });
      addBlock(geometry, { 0, -1.3f, -2 }, { 0.6f, -0.3f, 2 });
      addBlock(geometry, { 0.6f, -1.6f, -2 }, { 3, -0.6f, 2 });
    }
    else if (kind == "table")
    {
      addBlock(geometry, { -1, -0.05f, -1 }, { 1, 0, 1 });
    }
    else
    {
      addBlock(geometry, { -2, -0.02f, -0.05f }, { 2, 0, 0.05f });
    }

    return geometry;
  }

  struct Drop {
    Shape shape;
    glm::vec3 scale;
    glm::vec3 at;
    float turn;
  };

  struct Fall {
    float jump = 0.0f;   // the furthest a tick moved the body past its speed
    float gained = 0.0f; // the most its energy rose over what it started with
  };

  Fall fallOnto(const std::string& kind, const Drop& drop)
  {
    World world(awkward(kind));
    const auto body = world.add(drop.shape, drop.at);
    transformOf(body.object)->setScale(drop.scale);
    transformOf(body.object)->setRotation({ 0, 0, drop.turn });
    const float gravity = -body.body->getGravity() * PhysicsSystem::unitsPerMeter;
    const auto energy = [&body, gravity]
    {
      // A rigid body's velocity is its move over one tick.
      const glm::vec3 velocity = body.body->getVelocity() / tick;

      // The last term makes the sum exact in free fall, where a body moves before it speeds up.
      return 0.5f * glm::dot(velocity, velocity) + gravity * (body.position().y + 0.5f * velocity.y * tick);
    };

    const float start = energy();
    Fall fall;
    for (int step = 0; step < 2 * ticksPerSecond; ++step)
    {
      const glm::vec3 before = body.position();
      const float speed = glm::length(body.body->getVelocity());
      world.step();
      fall.jump = std::max(fall.jump, glm::distance(body.position(), before) - speed);
      fall.gained = std::max(fall.gained, energy() - start);
    }

    return fall;
  }
}

TEST(MeshPhysics, BodiesOnTrenchesStairsAndLedgesNeitherJumpNorGainEnergy)
{
  // The first is a plank and the second a box, each sunk a little, then others falling across the edges.
  const std::vector<Drop> drops{
    { Shape::box, { 2, 0.05f, 0.5f }, { 0.1f, 0.045f, 0 }, 0 },
    { Shape::box, { 1, 0.05f, 0.5f }, { 0.3f, 0.045f, 0 }, 0 },
    { Shape::box, { 0.5f, 0.5f, 0.5f }, { 0.55f, 1.2f, 0.1f }, 17 },
    { Shape::sphere, { 1, 1, 1 }, { 0.45f, 1.0f, 0.0f }, 0 },
    { Shape::capsule, { 1, 1, 1 }, { 0.2f, 1.4f, 0.0f }, 80 },
    { Shape::cylinder, { 1, 1, 1 }, { 0.6f, 1.1f, 0.0f }, 35 },
    { Shape::hull, { 0.5f, 0.5f, 0.5f }, { -0.55f, 1.2f, 0.0f }, 25 },
  };

  for (const std::string kind : { "trench", "pedestal", "stairs", "table", "ledge" })
  {
    for (size_t i = 0; i < drops.size(); ++i)
    {
      const Fall fall = fallOnto(kind, drops[i]);
      EXPECT_LT(fall.jump, 0.06f) << kind << " " << i;
      EXPECT_LT(fall.gained, 1.0f) << kind << " " << i;
    }
  }
}

TEST(MeshPhysics, AnUnsweptMoveMeetsAMeshWallOnlyWhenItCrossesTheGapToIt)
{
  Geometry geometry;
  geometry.quad({ 2, -3, -3 }, { 2, -3, 3 }, { 2, 3, 3 }, { 2, 3, -3 });
  // A floor well below, so the body is inside the mesh's bounds before it reaches the wall.
  geometry.quad({ -6, -3, -3 }, { -6, -3, 3 }, { 2, -3, 3 }, { 2, -3, -3 });
  World world(geometry);
  // A unit sphere-radius gap of 1 to the wall.
  const Body body = world.add(Shape::sphere, { 0.5f, 0, 0 });
  UnsweptMoveTest unswept(*world.scene.objectManager);

  EXPECT_FALSE(unswept.meets(*body.body, { 0.95f, 0, 0 }));
  EXPECT_TRUE(unswept.meets(*body.body, { 1.5f, 0, 0 }));
}
