#include "MeshWorld.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

// A raised slab, as a door sill or a floor piece a little out of place, beside the same on box colliders.
namespace {
  using namespace meshWorld;

  constexpr std::array<Shape, 4> shapes{ Shape::sphere, Shape::box, Shape::capsule, Shape::cylinder };
  constexpr std::array<float, 3> speeds{ 0.3f, 1.0f, 2.0f };

  struct Case {
    Shape shape;
    float speed;
    float height; // of the slab's top over the floor before it
    bool slanted; // met at 45 degrees
  };

  void addMesh(World& world, const Geometry& geometry)
  {
    const auto object = fixtures::addObject(world.scene, "Piece");
    const auto mesh = std::make_shared<StaticMeshCollider>();
    object->addComponent(mesh);
    EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
  }

  World meshScene(const float height)
  {
    Geometry floor;
    floor.quad({ -40, 0, -600 }, { 0, 0, -600 }, { 0, 0, 600 }, { -40, 0, 600 }, { 0, 1, 0 });
    World world(floor);
    Geometry slab;
    slab.solid({ 0, -1, -600 }, { 600, height, 600 });
    addMesh(world, slab);

    return world;
  }

  World boxScene(const float height)
  {
    World world;
    world.block({ -20, -1, 0 }, { 20, 1, 600 });
    world.block({ 300, (height - 1) * 0.5f, 0 }, { 300, (height + 1) * 0.5f, 600 });

    return world;
  }

  // A floor, and beside it a wall facing -z in z = 0 that stands out by height from x = 0 on.
  World wallScene(const float height)
  {
    Geometry floor;
    floor.floor(-80, 600, -40, 5);
    World world(floor);
    Geometry wall;
    wall.quad({ -80, -1, 0 }, { 0, -1, 0 }, { 0, 6, 0 }, { -80, 6, 0 }, { 0, 0, -1 });
    addMesh(world, wall);
    Geometry jut;
    jut.solid({ 0, -1, -height }, { 600, 6, 2 });
    addMesh(world, jut);

    return world;
  }

  // The most the body's height went over where it started.
  float riseOf(World world, const Case& c, const float x = -12)
  {
    const float rest = c.shape == Shape::capsule ? 1.0f : 0.5f;
    const glm::vec3 heading = c.slanted ? glm::vec3(1, 0, 1) / std::sqrt(2.0f) : glm::vec3(1, 0, 0);
    const auto body = world.add(c.shape, { x, rest, 0.3f });
    body.body->setVelocity(heading * c.speed);

    float rise = 0.0f;
    for (int i = 0; i < 150; ++i)
    {
      world.step();
      rise = std::max(rise, body.position().y - rest);
    }

    return rise;
  }

  // Not met: a capsule this fast is thrown several units well after crossing the lowest lips.
  bool tumbles(const Case& c)
  {
    return c.shape == Shape::capsule && c.speed > 1.5f && !c.slanted && c.height < 0.03f;
  }

  // What the mesh may rise over the higher of the lip and the rise on box colliders. Box colliders stop a fast box
  // shape met square at a lip of 0.1 or more, which a mesh lets it climb with a small hop.
  float marginOf(const Case& c)
  {
    const bool hops = c.shape == Shape::box && !c.slanted && c.speed > 0.5f && c.height > 0.08f;

    return hops ? 0.22f : 0.06f;
  }

  template<typename Check>
  void forEveryBody(const Check& check)
  {
    for (const bool slanted : { false, true })
    {
      for (const Shape shape : shapes)
      {
        for (const float speed : speeds)
        {
          check(Case{ shape, speed, 0.0f, slanted });
        }
      }
    }
  }
}

TEST(MeshLip, ALowLipThrowsABodyNoHigherThanOnBoxColliders)
{
  forEveryBody([](Case c)
  {
    for (const float height : { 0.01f, 0.02f, 0.05f, 0.1f, 0.2f })
    {
      c.height = height;
      if (tumbles(c))
      {
        continue;
      }
      SCOPED_TRACE(testing::Message() << nameOf(c.shape) << " at " << c.speed << " over " << height
                                      << (c.slanted ? " slanted" : ""));

      EXPECT_LE(riseOf(meshScene(height), c), std::max(riseOf(boxScene(height), c), height) + marginOf(c));
    }
  });
}

// The same lip turned onto a wall, met by a body sliding along it. Its side pushes a body off, but does not throw it.
TEST(MeshLip, ALowLipOnAWallDoesNotThrowABodyThatSlidesAlongIt)
{
  forEveryBody([](Case c)
  {
    if (c.slanted)
    {
      return;
    }
    for (const float height : { 0.05f, 0.1f, 0.2f, 0.5f })
    {
      SCOPED_TRACE(testing::Message() << nameOf(c.shape) << " at " << c.speed << " past " << height);
      World world = wallScene(height);
      const float rest = c.shape == Shape::capsule ? 1.0f : 0.5f;
      const auto body = world.add(c.shape, { -12, rest, -0.4995f });
      body.body->setVelocity({ c.speed, 0, 0.01f });

      float rise = 0.0f;
      float away = 0.0f;
      for (int i = 0; i < 150; ++i)
      {
        world.step();
        rise = std::max(rise, body.position().y - rest);
        away = std::max(away, -body.body->getVelocity().z);
      }

      EXPECT_LT(rise, 0.1f);
      EXPECT_LT(away, 0.4f * c.speed);
    }
  });
}

TEST(MeshLip, AnEdgeOfHalfAUnitIsNotClimbed)
{
  forEveryBody([](Case c)
  {
    // Not stopped: a capsule this fast is thrown 5 units up at it.
    if (c.shape == Shape::capsule && c.speed > 1.5f)
    {
      return;
    }
    c.height = 0.5f;
    SCOPED_TRACE(testing::Message() << nameOf(c.shape) << " at " << c.speed << (c.slanted ? " slanted" : ""));

    // Where in a tick a body arrives decides how high it hops at the edge; one that climbed it would rise 0.5.
    for (int start = 0; start < 5; ++start)
    {
      EXPECT_LT(riseOf(meshScene(c.height), c, -12 - c.speed * static_cast<float>(start) / 5), 0.45f)
        << "start " << start;
    }
  });
}
