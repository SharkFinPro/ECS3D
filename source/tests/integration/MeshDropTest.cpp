#include <gtest/gtest.h>

#include "MeshFixtures.h"
#include "objects/components/HingeJoint.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <string>
#include <vector>

// Bodies of every shape dropped at random turns on a mesh, held to the same drops on a box.
namespace {
  using namespace meshFixtures;
  using fixtures::addObject;
  using fixtures::transformOf;

  // A surface through the origin and the way it faces. A valley has a second one.
  struct Surface {
    const char* name;
    std::vector<glm::vec3> normals;
  };

  [[nodiscard]] std::vector<Surface> surfaces()
  {
    return { { "flat", { { 0, 1, 0 } } },
             { "slope", { glm::normalize(glm::vec3(0.4f, 1, 0.1f)) } },
             { "corner slope", { glm::normalize(glm::vec3(1, 1, 1)) } },
             { "valley", { glm::normalize(glm::vec3(1, 1, 0)), glm::normalize(glm::vec3(-1, 1.3f, 0)) } } };
  }

  // Half the width of the ground: a disc slides over 40 units down the steepest slope.
  constexpr float halfGround = 80.0f;

  [[nodiscard]] Geometry meshOf(const Surface& surface)
  {
    Geometry g;
    for (const glm::vec3& normal : surface.normals)
    {
      g.square({ 0, 0, 0 }, normal, halfGround, 3);
    }

    return g;
  }

  // Each surface as the top face of a thick slab.
  void addSlabs(World& world, const Surface& surface)
  {
    for (const glm::vec3& normal : surface.normals)
    {
      const auto object = addObject(world.scene, "slab", normal * -5.0f, { halfGround, 5, halfGround });
      const glm::vec3 axis = glm::cross(glm::vec3(0, 1, 0), normal);
      if (const float length = glm::length(axis); length > 1e-6f)
      {
        const glm::quat onto = glm::angleAxis(std::acos(std::clamp(normal.y, -1.0f, 1.0f)), axis / length);
        transformOf(object)->setRotation(glm::degrees(glm::eulerAngles(onto)));
      }
      fixtures::addBoxCollider(object);
    }
  }

  struct Drop {
    glm::vec3 at;
    glm::vec3 turn;
  };

  // How far the body's middle gets below the lowest surface it was dropped over. Zero or more stays in front.
  [[nodiscard]] float lowestMiddle(const Surface& surface, const Shape shape, const Drop& drop, const bool mesh)
  {
    World world = mesh ? World(meshOf(surface)) : World();
    if (!mesh)
    {
      addSlabs(world, surface);
    }
    const Body body = world.add(shape, drop.at, drop.turn);

    float lowest = 1e9f;
    for (int i = 0; i < 90; ++i)
    {
      world.step();
      for (const glm::vec3& normal : surface.normals)
      {
        lowest = std::min(lowest, glm::dot(body.middle(), normal));
      }
    }

    return lowest;
  }

  [[nodiscard]] std::vector<Drop> drops(const Surface& surface, const uint32_t seed, const int count)
  {
    std::mt19937 engine(seed);
    const auto in = [&engine](const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    };

    glm::vec3 up(0);
    for (const glm::vec3& normal : surface.normals)
    {
      up += normal;
    }
    up = glm::normalize(up);

    std::vector<Drop> all;
    for (int i = 0; i < count; ++i)
    {
      const float height = i % 3 == 0 ? in(1.2f, 1.6f) : in(1.6f, 4.0f);
      all.push_back({ up * height + glm::vec3(in(-0.3f, 0.3f), 0, in(-2, 2)), { in(0, 360), in(0, 360),
                                                                                in(0, 360) } });
    }

    return all;
  }

  void expectHeld(const Shape shape)
  {
    for (const Surface& surface : surfaces())
    {
      int fell = 0;
      int fellFromSlabs = 0;
      for (const Drop& drop : drops(surface, 17 + static_cast<uint32_t>(shape), 8))
      {
        fell += lowestMiddle(surface, shape, drop, true) < 0.0f ? 1 : 0;
        fellFromSlabs += lowestMiddle(surface, shape, drop, false) < 0.0f ? 1 : 0;
      }
      EXPECT_EQ(fellFromSlabs, 0) << shapeNames[static_cast<size_t>(shape)] << " " << surface.name;
      EXPECT_EQ(fell, 0) << shapeNames[static_cast<size_t>(shape)] << " " << surface.name;
    }
  }
}

TEST(MeshDrop, Spheres)
{
  expectHeld(Shape::sphere);
}

TEST(MeshDrop, Boxes)
{
  expectHeld(Shape::box);
}

TEST(MeshDrop, Capsules)
{
  expectHeld(Shape::capsule);
}

TEST(MeshDrop, Cylinders)
{
  expectHeld(Shape::cylinder);
}

TEST(MeshDrop, ThinDiscs)
{
  expectHeld(Shape::disc);
}

TEST(MeshDrop, Rods)
{
  expectHeld(Shape::rod);
}

TEST(MeshDrop, Pyramids)
{
  expectHeld(Shape::pyramid);
}

TEST(MeshDrop, Wedges)
{
  expectHeld(Shape::wedge);
}

TEST(MeshDrop, LopsidedHulls)
{
  expectHeld(Shape::lopsided);
}

// A hull whose bounding box has its middle outside it, set down on its long face.
TEST(MeshDrop, ALopsidedHullSetDownOnItsLongFaceStaysOnASlope)
{
  const glm::vec3 normal = glm::normalize(glm::vec3(1, 1, 1));
  const Surface surface{ "corner slope", { normal } };
  for (const float height : { 0.001f, 0.05f, 0.3f })
  {
    World world(meshOf(surface));
    const Body body = world.add(Shape::lopsided, normal * (1.0f / std::sqrt(3.0f) + height));

    world.run(80);

    EXPECT_GT(glm::dot(body.middle(), normal), 0.1f) << height;
  }
}

TEST(MeshDrop, AThrownBallWakesAndMovesABoxAsleepOnAMesh)
{
  World world(meshOf({ "flat", { { 0, 1, 0 } } }));
  const Body box = world.add(Shape::box, { 0, 0.5f, 0 });
  world.run(200);
  ASSERT_TRUE(box.body->isAsleep());

  const Body ball = world.add(Shape::sphere, { -4, 0.5f, 0 });
  ball.body->setVelocity({ 0.3f, 0, 0 });
  world.run(100);

  EXPECT_GT(box.position().x, 0.3f);
  EXPECT_NEAR(box.position().y, 0.5f, 0.05f);
  EXPECT_NEAR(ball.position().y, 0.5f, 0.05f);
}

TEST(MeshDrop, TwoBoxesHingedTogetherRestOnAMeshWithTheirJoint)
{
  World world(meshOf({ "flat", { { 0, 1, 0 } } }));
  const Body first = world.add(Shape::box, { 0, 1.5f, 0 });
  const Body second = world.add(Shape::box, { 1.2f, 1.5f, 0 });
  auto joint = std::make_shared<HingeJoint>();
  first.object->addComponent(joint);
  joint->setConnectedObject(second.object->getUUID());
  joint->setAnchor({ 1.2f, 0, 0 });
  joint->setAxis({ 0, 0, 1 });

  world.run(250);

  EXPECT_NEAR(first.position().y, 0.5f, 0.05f);
  EXPECT_NEAR(second.position().y, 0.5f, 0.05f);
  EXPECT_NEAR(glm::distance(first.position(), second.position()), 1.2f, 0.05f);
}
