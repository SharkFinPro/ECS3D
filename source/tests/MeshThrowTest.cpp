#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "MeshThrowFixtures.h"
#include "MeshWorld.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>

// Bodies on a static mesh held to the same bodies on box colliders of the same shape.
namespace {
  using namespace meshWorld;
  using namespace meshThrowFixtures;
  using fixtures::addObject;
  using fixtures::transformOf;
  using physicsFixtures::addBody;

  // The floor stops the sphere first, so it meets the wall only as turned by the floor.
  TEST(MeshThrow, AFastBodyDoesNotLeaveThroughTheSecondSurfaceOfACorner)
  {
    Geometry g;
    g.floor(-10, 10, -10, 10);
    g.quad({ 10, 0, -10 }, { 10, 0, 10 }, { 10, 10, 10 }, { 10, 10, -10 }, { -1, 0, 0 });
    for (const float scale : { 1.0f, 0.6f, 0.3f, 0.2f })
    {
      World world(g);
      const Body body = world.add(Shape::sphere, { 10 - 2.077f * scale, 0.5f + 0.265f * scale, 0 });
      body.body->setVelocity(glm::vec3(3.452f, -2.933f, 0) * scale);
      world.collisions.fixedUpdate(*world.scene.objectManager, tick);
      for (int i = 0; i < 100; ++i)
      {
        world.step();
        ASSERT_LT(body.position().x, 10.0f) << scale;
        ASSERT_GT(body.position().y, 0.0f) << scale;
      }
    }
  }

  // Each goes past the ledge's edge more than its own size in a tick: one is turned there, one comes through the top.
  TEST(MeshThrow, AFastBodyPastALedgesEdgeDoesNotEndUpInTheLedge)
  {
    const Geometry geometry = geometryOf(Place::ledge);
    const Throw box{ { 0.9644f, 1.2169f, 0 }, { -1.4116f, -1.8811f, -0.6097f }, { 171.1584f, 169.1208f, 96.6132f } };
    const Throw hull{ { 0.3165f, 1.9634f, 0 }, { -0.8156f, -1.5016f, 0.9400f }, { 292.1796f, 58.4136f, 350.5968f } };

    EXPECT_FALSE(run(World(geometry), Place::ledge, Shape::box, box, 150).escaped);
    EXPECT_FALSE(run(World(geometry), Place::ledge, Shape::hull, hull, 150).escaped);
  }

  // Strips a unit wide whose cuts do not meet those of the strips beside them.
  [[nodiscard]] Geometry tJunctionFloor()
  {
    Geometry g;
    for (int i = -10; i < 10; ++i)
    {
      const float x = static_cast<float>(i);
      const float offset = (i & 1) != 0 ? 0.37f : 0.0f;
      if (offset > 0.0f)
      {
        g.floor(x, x + 1, -10, -10 + offset);
      }
      for (int cell = 0; cell < 20; ++cell)
      {
        const float z = -10 + offset + static_cast<float>(cell);
        g.floor(x, x + 1, z, std::min(z + 1, 10.0f));
      }
    }

    return g;
  }

  TEST(MeshThrow, SlidingOverTJunctionsIsAsSmoothAsABoxFloor)
  {
    expectAsSmoothAsABoxFloor(tJunctionFloor());
  }

  TEST(MeshThrow, AFastBodyStopsAtAWallOneTriangleThick)
  {
    Geometry g;
    g.floor(-20, 20, -20, 20);
    g.quad({ 5, 0, -5 }, { 5, 0, 5 }, { 5, 6, 5 }, { 5, 6, -5 }, { -1, 0, 0 });
    for (int shape = 0; shape < 5; ++shape)
    {
      for (const float speed : { 1.0f, 2.5f, 6.0f, 20.0f })
      {
        World world(g);
        const Body body = world.add(static_cast<Shape>(shape), { 0, 1.7f, 0 });
        body.body->setVelocity({ speed, 0, 0 });
        world.collisions.fixedUpdate(*world.scene.objectManager, tick);
        for (int i = 0; i < 30; ++i)
        {
          world.step();
          ASSERT_LT(body.position().x, 5.0f) << shapeNames[shape] << " at " << speed;
        }
      }
    }
  }
}
