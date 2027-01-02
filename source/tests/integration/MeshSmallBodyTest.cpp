#include "MeshWorld.h"

#include <gtest/gtest.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

// Bodies a tenth across, to which a step of that height is a wall, and one far larger than a lip.
namespace {
  using namespace meshWorld;

  constexpr float half = 0.05f;
  constexpr std::array<Shape, 2> smallShapes{ Shape::sphere, Shape::box };
  constexpr std::array<float, 3> speeds{ 0.3f, 1.0f, 2.0f };

  enum class Edge { solid, sheet, boxes };

  void addMesh(World& world, const Geometry& geometry)
  {
    const auto object = fixtures::addObject(world.scene, "Piece");
    const auto mesh = std::make_shared<StaticMeshCollider>();
    object->addComponent(mesh);
    EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
  }

  // A floor before x = 0 and a floor height above it after.
  World stepWorld(const Edge edge, const float height)
  {
    if (edge == Edge::boxes)
    {
      World world;
      world.block({ -20, -1, 0 }, { 20, 1, 600 });
      world.block({ 300, (height - 1) * 0.5f, 0 }, { 300, (height + 1) * 0.5f, 600 });

      return world;
    }

    Geometry floor;
    floor.floor(-40, 0, -600, 600);
    World world(floor);
    Geometry top;
    if (edge == Edge::solid)
    {
      top.solid({ 0, -1, -600 }, { 600, height, 600 });
    }
    else
    {
      top.floor(0, 600, -600, 600, height);
    }
    addMesh(world, top);

    return world;
  }

  Body addSmall(World& world, const Shape shape, const glm::vec3& at)
  {
    const auto object = fixtures::addObject(world.scene, nameOf(shape), at,
                                            glm::vec3(shape == Shape::box ? half : 1.0f));
    std::shared_ptr<Collider> collider;
    if (shape == Shape::box)
    {
      collider = fixtures::addBoxCollider(object);
    }
    else
    {
      collider = fixtures::addSphereCollider(object, half);
    }

    return { object, physicsFixtures::addBody(object, true), collider };
  }

  struct Outcome {
    float rise = 0.0f;
    glm::vec3 end{ 0 };
  };

  Outcome roll(World world, const Shape shape, const float speed, const bool slanted)
  {
    const glm::vec3 heading = slanted ? glm::vec3(1, 0, 1) / std::sqrt(2.0f) : glm::vec3(1, 0, 0);
    const auto body = addSmall(world, shape, { -6, half, 0.3f });
    body.body->setVelocity(heading * speed);

    Outcome outcome;
    for (int i = 0; i < 150; ++i)
    {
      world.step();
      outcome.rise = std::max(outcome.rise, body.position().y - half);
    }
    outcome.end = body.position();

    return outcome;
  }

  template<typename Check>
  void forEveryRoll(const Check& check)
  {
    for (const Shape shape : smallShapes)
    {
      for (const float speed : speeds)
      {
        for (const bool slanted : { false, true })
        {
          SCOPED_TRACE(testing::Message() << nameOf(shape) << " at " << speed << (slanted ? " slanted" : ""));
          check(shape, speed, slanted);
        }
      }
    }
  }
}

TEST(MeshSmallBody, AStepItsOwnHeightIsNotClimbed)
{
  forEveryRoll([](const Shape shape, const float speed, const bool slanted)
  {
    for (const float height : { 0.1f, 0.15f })
    {
      const auto reference = roll(stepWorld(Edge::boxes, height), shape, speed, slanted);
      for (const Edge edge : { Edge::solid, Edge::sheet })
      {
        SCOPED_TRACE(testing::Message() << (edge == Edge::solid ? "solid " : "sheet ") << height);
        const auto outcome = roll(stepWorld(edge, height), shape, speed, slanted);

        EXPECT_LE(outcome.rise, reference.rise + 0.05f) << "boxes " << reference.rise << " end " << outcome.end.x
                                                        << " " << outcome.end.y;
        EXPECT_FALSE(outcome.end.x > 0.0f && outcome.end.y > height) << "on top at " << outcome.end.x;
      }
    }
  });
}

TEST(MeshSmallBody, AFlushSeamIsCrossedWithoutAHop)
{
  forEveryRoll([](const Shape shape, const float speed, const bool slanted)
  {
    const auto outcome = roll(stepWorld(Edge::sheet, 0.0f), shape, speed, slanted);
    const auto reference = roll(stepWorld(Edge::boxes, 0.0f), shape, speed, slanted);

    EXPECT_LT(outcome.rise, 0.01f);
    // Friction ends the slower rolls, before the seam for a cube.
    EXPECT_NEAR(outcome.end.x, reference.end.x, 0.01f * std::abs(reference.end.x - (-6.0f)) + 0.01f);
  });
}

TEST(MeshSmallBody, ALargeBodyClimbsNoHigherALipForItsSize)
{
  // A box 5 high slides up onto a lip of 0.2 as a body one high does. One of 0.25 trips it over.
  for (const float height : { 0.2f, 0.25f })
  {
    SCOPED_TRACE(testing::Message() << "over " << height);
    World world = stepWorld(Edge::sheet, height);
    const auto object = fixtures::addObject(world.scene, "Large", { -4, 2.5f, 0 }, glm::vec3(2.5f));
    fixtures::addBoxCollider(object);
    const auto body = physicsFixtures::addBody(object, true);
    body->setVelocity({ 0.6f, 0, 0 });

    float rise = 0.0f;
    for (int i = 0; i < 40; ++i)
    {
      world.step();
      rise = std::max(rise, fixtures::transformOf(object)->getPosition().y - 2.5f);
    }

    EXPECT_GT(fixtures::transformOf(object)->getPosition().x + 2.5f, 1.0f);
    if (height < 0.205f)
    {
      EXPECT_LT(rise, 0.3f);
    }
    else
    {
      EXPECT_GT(rise, 0.5f);
    }
  }
}
