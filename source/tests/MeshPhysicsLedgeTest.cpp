#include <gtest/gtest.h>

#include "MeshWorld.h"
#include "UnsweptMotion.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

// Unswept moves, and the cost of many bodies on a large mesh.
namespace {
  using namespace meshWorld;

  constexpr int ticksPerSecond = 50;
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
