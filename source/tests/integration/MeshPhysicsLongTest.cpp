#include <gtest/gtest.h>

#include "MeshPhysicsFixtures.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {
  using namespace meshPhysicsFixtures;
  using namespace meshWorld;
  using fixtures::transformOf;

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
}

TEST(MeshPhysicsLong, ABallRollsOverAThousandTrianglesAsOverABox)
{
  ASSERT_GT(ground(23).indices.size() / 3, 1000u);

  for (const glm::vec3 direction : { glm::vec3(1, 0, 0), glm::vec3(0, 0, -1), glm::vec3(0.8f, 0, 0.6f),
                                     glm::vec3(-0.6f, 0, -0.8f), glm::vec3(0.7071f, 0, 0.7071f) })
  {
    expectAsSmoothAsABox(Shape::sphere, direction * 0.05f);
    expectAsSmoothAsABox(Shape::sphere, direction * 0.4f);
  }
}

TEST(MeshPhysicsLong, EveryShapeSlidesOverTheSameFloorWithoutACatch)
{
  for (const Shape shape : { Shape::box, Shape::capsule, Shape::cylinder, Shape::hull })
  {
    for (const glm::vec3 direction : { glm::vec3(1, 0, 0), glm::vec3(0.8f, 0, 0.6f) })
    {
      expectAsSmoothAsABox(shape, direction * 0.2f);
    }
  }
}

TEST(MeshPhysicsLong, AFastTiltedBodyDoesNotTurnThroughAThinWall)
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

TEST(MeshPhysicsLong, ATickIsTheSameOnOneThreadAsOnMany)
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
