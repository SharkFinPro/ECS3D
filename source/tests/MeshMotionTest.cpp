#include "KinematicFixtures.h"
#include "MeshGeometry.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <memory>
#include <string>

// Static meshes beside kinematic bodies, and under a body whose center of mass is off its middle.
namespace {
  using fixtures::addObject;
  using fixtures::expectNear;
  using fixtures::transformOf;
  using namespace hingeFixtures;
  using namespace kinematicFixtures;

  std::shared_ptr<Object> meshIn(World& world, const meshFixtures::Geometry& geometry)
  {
    const auto object = addObject(world.scene, "Mesh");
    auto collider = std::make_shared<StaticMeshCollider>();
    object->addComponent(collider);
    EXPECT_TRUE(collider->setMesh(geometry.positions, geometry.indices));

    return object;
  }

  // A square floor at y = 0.
  meshFixtures::Geometry floorGeometry()
  {
    meshFixtures::Geometry geometry;
    geometry.square({ 0, 0, 0 }, { 0, 1, 0 }, 20.0f);

    return geometry;
  }
}

TEST(MeshMotion, AKinematicBodyAndAStaticMeshDoNotMeet)
{
  World world(false);
  const auto mesh = meshIn(world, floorGeometry());
  const auto box = cube(world, "Box", { 0, 0.3f, 0 });
  const auto ball = world.wheel("Ball", { 3, 1.0f, 0 }, 1.0f);
  for (const auto& part : { box, ball })
  {
    part.body->setKinematic(true);
    drive(part, { 0, -2, 0 });
  }

  // Enters are the last tick's only, so each tick is read.
  for (int i = 0; i < 26; ++i)
  {
    world.step();
    ASSERT_TRUE(world.collisions.getCollisionEnters().empty()) << "tick " << i;
  }

  expectNear(box.position(), { 0, -0.7f, 0 }, 1e-3f);
  expectNear(ball.position(), { 3, 0, 0 }, 1e-3f);
  EXPECT_EQ(transformOf(mesh)->getPosition(), glm::vec3(0));
}

TEST(MeshMotion, APlatformCarriesABoxUntilAMeshWallStopsIt)
{
  World world(false);
  meshFixtures::Geometry wall;
  wall.square({ 2, 2, 0 }, { -1, 0, 0 }, 1.5f);
  meshIn(world, wall);
  const auto platform = platformIn(world);
  const auto box = cube(world, "Box", { 0, 1.0f, 0 });
  world.run(25);
  drive(platform, { 2, 0, 0 });

  world.run(150);

  EXPECT_GT(platform.position().x, 5.0f);
  EXPECT_NEAR(box.position().x, 1.5f, 0.05f);
  EXPECT_NEAR(box.position().y, 1.0f, 0.02f);
}

TEST(MeshMotion, ASlantedPressSqueezesABallOnAMeshOutAside)
{
  World world(false);
  meshIn(world, floorGeometry());
  const auto press = platformIn(world, { 2, 0.3f, 2 }, { 0, 3, 0 });
  transformOf(press.object)->setRotation({ 0, 0, 25 });
  const auto ball = world.wheel("Ball", { 0, 0.5f, 0 }, 1.0f);
  press.body->setFriction(0.0f);
  ball.body->setFriction(0.0f);
  world.run(20);
  drive(press, { 0, -2, 0 });

  world.run(55);

  EXPECT_NEAR(ball.speed().x, 2.0f / std::tan(glm::radians(25.0f)), 0.3f);
  EXPECT_GT(ball.position().y, 0.49f);
}

TEST(MeshMotion, ABoxWithItsCenterOfMassOverhangingTipsOnAMeshAsOnABox)
{
  World onBox;
  World onMesh(false);
  meshIn(onMesh, floorGeometry());
  const auto boxPart = cube(onBox, "Box", { 0, 0.5f, 0 });
  const auto meshPart = cube(onMesh, "Box", { 0, 0.5f, 0 });
  for (const auto& part : { boxPart, meshPart })
  {
    part.body->setCenterOfMass({ 1.6f, 0, 0 });
  }

  // The two tip alike until they land; how a corner bounces differs, so then only the pose at rest is compared.
  for (int i = 0; i < 100; ++i)
  {
    onBox.step();
    onMesh.step();
    if (i < 20)
    {
      expectNear(meshPart.position(), boxPart.position(), 0.01f);
      expectNear(meshPart.orientation() * glm::vec3(0, 1, 0), boxPart.orientation() * glm::vec3(0, 1, 0), 0.01f);
    }
  }

  expectNear(meshPart.position(), boxPart.position(), 0.02f);
  expectNear(meshPart.orientation() * glm::vec3(0, 1, 0), boxPart.orientation() * glm::vec3(0, 1, 0), 0.01f);
  // It rolled onto the side its weight hangs over.
  EXPECT_LT((meshPart.orientation() * glm::vec3(0, 1, 0)).y, 0.5f);
}
