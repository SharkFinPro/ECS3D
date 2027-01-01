#include <gtest/gtest.h>

#include "MeshFixtures.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>

// Small floors, and a mesh floor held to a box collider's where nothing hits a corner off center.
namespace {
  using meshFixtures::Body;
  using meshFixtures::Shape;
  using meshFixtures::World;

  // A square floor at y = 0 of half size half.
  meshFixtures::Geometry floorOf(const float half)
  {
    meshFixtures::Geometry geometry;
    geometry.square({ 0, 0, 0 }, { 0, 1, 0 }, half);

    return geometry;
  }

  // The same floor as a box collider and as a mesh, each with a body, stepped together.
  struct Pair {
    World onBox;
    World onMesh{ floorOf(20.0f) };

    Pair()
    {
      const auto floor = fixtures::addObject(onBox.scene, "Floor", { 0, -1, 0 }, { 20, 1, 20 });
      fixtures::addBoxCollider(floor);
    }
  };

  void expectAlike(const Body& mesh, const Body& box, const float tolerance, const int tick)
  {
    EXPECT_LT(glm::length(mesh.position() - box.position()), tolerance) << tick;
    EXPECT_LT(glm::length(mesh.body->getVelocity() - box.body->getVelocity()), tolerance) << tick;
  }
}

TEST(MeshPhysicsGround, ABodyThrownAtASmallFloorStaysOnItsFront)
{
  for (const Shape shape : { Shape::sphere, Shape::capsule })
  {
    World world(floorOf(1.0f));
    const Body body = world.add(shape, { 0, 2, 0 });
    int fellThrough = 0;
    for (float height = 0.05f; height < 1.5f; height += 0.2f)
    {
      for (float speed = 0.05f; speed < 3.0f; speed += 0.15f)
      {
        fixtures::transformOf(body.object)->setPosition({ 0, height, 0 });
        fixtures::transformOf(body.object)->setRotation(glm::vec3(0));
        body.body->setVelocity({ 0, -speed, 0 });
        body.body->setAngularVelocity(glm::vec3(0));
        world.run(12);
        fellThrough += body.position().y < -0.05f ? 1 : 0;
      }
    }

    EXPECT_EQ(fellThrough, 0) << meshFixtures::shapeNames[static_cast<size_t>(shape)];
  }
}

TEST(MeshPhysicsGround, ABodyUnderAFloorKeepsItsWayDown)
{
  World world(floorOf(50.0f));
  const Body ball = world.add(Shape::sphere, { 0, -0.3f, 0 }, glm::vec3(0), false);
  ball.body->setVelocity({ 0, -1, 0 });

  world.step();

  EXPECT_NEAR(ball.position().y, -1.3f, 0.01f);
}

TEST(MeshPhysicsGround, ADroppedBodyBouncesAsOffABox)
{
  for (const Shape shape : { Shape::sphere, Shape::box })
  {
    Pair pair;
    const Body box = pair.onBox.add(shape, { 0, 4, 0 });
    const Body mesh = pair.onMesh.add(shape, { 0, 4, 0 });
    box.collider->setBounciness(0.8f);
    mesh.collider->setBounciness(0.8f);

    float highestSpeedUp = 0.0f;
    for (int i = 0; i < 100; ++i)
    {
      pair.onBox.step();
      pair.onMesh.step();
      highestSpeedUp = std::max(highestSpeedUp, mesh.body->getVelocity().y);
      expectAlike(mesh, box, 0.05f, i);
    }

    EXPECT_GT(highestSpeedUp, 0.1f);
  }
}

TEST(MeshPhysicsGround, ABodyWithALockedAxisSlidesAsOnABox)
{
  Pair pair;
  const Body box = pair.onBox.add(Shape::box, { 0, 0.5f, 0 });
  const Body mesh = pair.onMesh.add(Shape::box, { 0, 0.5f, 0 });
  for (const Body& body : { box, mesh })
  {
    body.body->setLockedMovement(1); // x
    body.body->setVelocity({ 0.2f, 0, 0.2f });
  }

  for (int i = 0; i < 100; ++i)
  {
    pair.onBox.step();
    pair.onMesh.step();
    expectAlike(mesh, box, 0.05f, i);
  }

  EXPECT_NEAR(mesh.position().x, 0.0f, 1e-4f);
  EXPECT_GT(mesh.position().z, 0.5f);
}

TEST(MeshPhysicsGround, ASpinningRodTurnsAsOnABox)
{
  Pair pair;
  const Body box = pair.onBox.add(Shape::rod, { 0, 0.1f, 0 }, { 0, 0, 90 });
  const Body mesh = pair.onMesh.add(Shape::rod, { 0, 0.1f, 0 }, { 0, 0, 90 });
  box.body->setAngularVelocity({ 0, 360, 0 });
  mesh.body->setAngularVelocity({ 0, 360, 0 });

  for (int i = 0; i < 50; ++i)
  {
    pair.onBox.step();
    pair.onMesh.step();
    expectAlike(mesh, box, 0.05f, i);
    EXPECT_LT(glm::length(mesh.body->getAngularVelocity() - box.body->getAngularVelocity()), 15.0f) << i;
  }
}
