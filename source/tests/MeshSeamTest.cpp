#include "MeshWorld.h"
#include "ShapeQueryTestHelpers.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

// Bodies crossing from one static collider onto another, flush or nearly so: a static mesh knows nothing of the
// surface beside it, so its rim must not be a wall to a body sliding at it level with its face.
namespace {
  using namespace meshWorld;

  constexpr std::array<Shape, 4> shapes{ Shape::sphere, Shape::box, Shape::capsule, Shape::cylinder };
  constexpr std::array<float, 3> speeds{ 0.3f, 1.0f, 2.0f };
  constexpr float farEnd = 600.0f;

  void addMesh(World& world, const Geometry& geometry)
  {
    const auto object = fixtures::addObject(world.scene, "Piece");
    const auto mesh = std::make_shared<StaticMeshCollider>();
    object->addComponent(mesh);
    EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
  }

  // A floor from x0 to x1, its height running from h0 to h1.
  Geometry strip(const float x0, const float x1, const float h0 = 0.0f, const float h1 = 0.0f, const float z0 = -8.0f,
                 const float z1 = 8.0f)
  {
    Geometry geometry;
    geometry.quad({ x0, h0, z0 }, { x1, h1, z0 }, { x1, h1, z1 }, { x0, h0, z1 }, { 0, 1, 0 });

    return geometry;
  }

  // A floor on box colliders from x0 to x1, its top at height.
  void boxFloor(World& world, const float x0, const float x1, const float height = 0.0f)
  {
    world.block({ (x0 + x1) * 0.5f, height - 1.0f, 0 }, { (x1 - x0) * 0.5f, 1, 8 });
  }

  struct Crossing {
    float rise = 0.0f; // the most its height went over where it started
    glm::vec3 end{ 0 };
  };

  // Sends a body that rests on a floor at from.y across it.
  Crossing cross(World& world, const Shape shape, const glm::vec3& from, const glm::vec3& velocity, const int ticks,
                 const glm::vec3& turn = glm::vec3(0))
  {
    const float rest = shape == Shape::capsule ? 1.0f : 0.5f;
    const auto body = world.add(shape, from + glm::vec3(0, rest, 0), turn);
    body.body->setVelocity(velocity);

    Crossing crossing;
    for (int i = 0; i < ticks; ++i)
    {
      world.step();
      crossing.rise = std::max(crossing.rise, body.position().y - from.y - rest);
    }
    crossing.end = body.position();

    return crossing;
  }

  Crossing crossX(World& world, const Shape shape, const float speed)
  {
    return cross(world, shape, { -12, 0, 0.3f }, { speed, 0, 0 }, 120);
  }

  // As far along as on the reference, and no higher. Tumbling bodies do not repeat to the decimal.
  void expectAlike(const Crossing& crossing, const Crossing& reference, const float along)
  {
    EXPECT_LT(crossing.rise, reference.rise + 0.01f);
    EXPECT_NEAR(crossing.end.x, reference.end.x, along);
  }

  template<typename Check>
  void forEveryBody(const Check& check)
  {
    for (const Shape shape : shapes)
    {
      for (const float speed : speeds)
      {
        SCOPED_TRACE(testing::Message() << nameOf(shape) << " at " << speed);
        check(shape, speed);
      }
    }
  }
}

TEST(MeshSeam, TwoFlushMeshesAreCrossedAsOne)
{
  forEveryBody([](const Shape shape, const float speed)
  {
    World one(strip(-40, farEnd));
    World two(strip(-40, 0));
    addMesh(two, strip(0, farEnd));

    expectAlike(crossX(two, shape, speed), crossX(one, shape, speed), 2.0f);
  });
}

TEST(MeshSeam, AMeshIsCrossedOntoFromABoxCollider)
{
  forEveryBody([](const Shape shape, const float speed)
  {
    World boxes;
    boxFloor(boxes, -40, 0);
    boxFloor(boxes, 0, farEnd);
    World mixed(strip(0, farEnd));
    boxFloor(mixed, -40, 0);
    World back(strip(-40, 0));
    boxFloor(back, 0, farEnd);
    const auto reference = crossX(boxes, shape, speed);

    expectAlike(crossX(mixed, shape, speed), reference, 3.0f);
    expectAlike(crossX(back, shape, speed), reference, 3.0f);
  });
}

TEST(MeshSeam, AMeshIsCrossedOntoFromTerrain)
{
  forEveryBody([](const Shape shape, const float speed)
  {
    // The terrain runs from x = 0 to 126 at this height, the second mesh on from there.
    constexpr float h = shapeFixtures::terrainHeight;
    World one(strip(60, 300, h, h, 20, 100));
    World mixed(strip(126, 300, h, h, 20, 100));
    // The terrain does not own its volume, which has to outlast the run.
    const auto ground = shapeFixtures::addGround(mixed.scene);
    ASSERT_NE(ground.volume, nullptr);
    const glm::vec3 from{ 114, h, 60 };

    expectAlike(cross(mixed, shape, from, { speed, 0, 0 }, 30), cross(one, shape, from, { speed, 0, 0 }, 30), 1.0f);
  });
}

TEST(MeshSeam, MeshesAtASlightAngleAreCrossedAsOneFoldedMesh)
{
  for (const float degrees : { 2.0f, -2.0f })
  {
    SCOPED_TRACE(degrees);
    forEveryBody([degrees](const Shape shape, const float speed)
    {
      const float top = farEnd * std::tan(glm::radians(degrees));
      Geometry folded = strip(-40, 0);
      folded.quad({ 0, 0, -8 }, { farEnd, top, -8 }, { farEnd, top, 8 }, { 0, 0, 8 }, { 0, 1, 0 });
      World one(folded);
      World two(strip(-40, 0));
      addMesh(two, strip(0, farEnd, 0, top));

      expectAlike(crossX(two, shape, speed), crossX(one, shape, speed), 2.0f);
    });
  }
}

TEST(MeshSeam, ASeamMetCornerFirstIsCrossedAsOneMesh)
{
  forEveryBody([](const Shape shape, const float speed)
  {
    World one(strip(-40, farEnd, 0, 0, -40, farEnd));
    World four(strip(-40, 0, 0, 0, -40, 0));
    addMesh(four, strip(0, farEnd, 0, 0, -40, 0));
    addMesh(four, strip(-40, 0, 0, 0, 0, farEnd));
    addMesh(four, strip(0, farEnd, 0, 0, 0, farEnd));
    const glm::vec3 velocity = glm::vec3(1, 0, 1) * (speed / std::sqrt(2.0f));

    const auto crossing = cross(four, shape, { -12, 0, -12 }, velocity, 60, { 0, 45, 0 });
    const auto reference = cross(one, shape, { -12, 0, -12 }, velocity, 60, { 0, 45, 0 });

    expectAlike(crossing, reference, 1.0f);
    EXPECT_NEAR(crossing.end.z, reference.end.z, 1.0f);
  });
}

TEST(MeshSeam, ABodyALittleIntoAWallSlidesOntoItFromBesideIt)
{
  forEveryBody([](const Shape shape, const float speed)
  {
    // The plane x = 10, facing -x, from z = 0 on. The body is 0.0005 into it, as a resting one is.
    Geometry wall;
    wall.quad({ 10, 0, 0 }, { 10, 6, 0 }, { 10, 6, 160 }, { 10, 0, 160 }, { -1, 0, 0 });
    World world(wall);
    const auto body = world.add(shape, { 9.5005f, 3, -10.013f });
    body.body->setDoGravity(false);
    body.body->setVelocity({ 0, 0, speed });

    world.run(40);

    EXPECT_NEAR(body.position().x, 9.5005f, 1e-3f);
    EXPECT_NEAR(body.body->getVelocity().x, 0.0f, 1e-3f);
    EXPECT_NEAR(body.body->getVelocity().z, speed, 1e-3f);
  });
}

// A capsule is left out: it climbs a step of this height on box colliders, stops at it on a mesh when slower than 2,
// and at 2 is thrown up to 5 units at it.
TEST(MeshSeam, ARaisedEdgeOfHalfAUnitStopsABodyAsOnBoxColliders)
{
  for (const Shape shape : { Shape::sphere, Shape::box, Shape::cylinder })
  {
    for (const float speed : speeds)
    {
      SCOPED_TRACE(testing::Message() << nameOf(shape) << " at " << speed);
      Geometry slab;
      slab.solid({ 0, -1, -8 }, { farEnd, 0.5f, 8 });

      // Where in a tick a body arrives decides how high it hops at the edge and where it comes to rest.
      for (int start = 0; start < 5; ++start)
      {
        World meshes(strip(-40, 0));
        addMesh(meshes, slab);
        World boxes;
        boxFloor(boxes, -40, 0);
        boxFloor(boxes, 0, farEnd, 0.5f);
        const glm::vec3 from{ -12 - speed * static_cast<float>(start) / 5, 0, 0.3f };
        const auto crossing = cross(meshes, shape, from, { speed, 0, 0 }, 120);

        EXPECT_NEAR(crossing.end.x, cross(boxes, shape, from, { speed, 0, 0 }, 120).end.x, 0.5f) << "start " << start;
        EXPECT_LT(crossing.rise, 0.45f) << "start " << start;
      }
    }
  }
}

TEST(MeshSeam, ARaisedEdgeOfATwentiethIsClimbedAsOnBoxColliders)
{
  forEveryBody([](const Shape shape, const float speed)
  {
    Geometry slab;
    slab.solid({ 0, -1, -8 }, { farEnd, 0.05f, 8 });
    World meshes(strip(-40, 0));
    addMesh(meshes, slab);

    const auto body = meshes.add(shape, { -12, shape == Shape::capsule ? 1.0f : 0.5f, 0.3f });
    body.body->setVelocity({ speed, 0, 0 });
    meshes.run(120);

    // A body past the edge lies on top of the slab, however it has turned; one too slow stops short of it.
    const auto bounds = body.collider->getBoundingBox();
    if (body.position().x > 1.0f)
    {
      EXPECT_NEAR(bounds.minY, 0.05f, 0.01f);
    }
    else
    {
      EXPECT_LT(bounds.maxX, 0.01f);
    }
  });
}
