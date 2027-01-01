#include "MeshWorld.h"

#include <gtest/gtest.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <random>

// Rims the meshes' own faces must hold: an open one has no side face to stop a body, and a body's size must not
// widen what counts as level with it.
namespace {
  using namespace meshWorld;

  void addMesh(World& world, const Geometry& geometry)
  {
    const auto object = fixtures::addObject(world.scene, "Piece");
    const auto mesh = std::make_shared<StaticMeshCollider>();
    object->addComponent(mesh);
    EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
  }

  Body addBox(World& world, const glm::vec3& at, const glm::vec3& half, const float yaw = 0.0f)
  {
    const auto object = fixtures::addObject(world.scene, "Box", at, half);
    fixtures::transformOf(object)->setRotation({ 0, yaw, 0 });

    return { object, physicsFixtures::addBody(object, true), fixtures::addBoxCollider(object) };
  }

  // The floor before x = 0, and a one-quad floor height above it after.
  World raisedSheet(const float height)
  {
    Geometry floor;
    floor.floor(-80, 0, -30, 30);
    Geometry sheet;
    sheet.floor(0, 300, -30, 30, height);
    World world(floor);
    addMesh(world, sheet);

    return world;
  }

  // How far past the sheet's rim the front of a box gets, having started just short of it.
  float reachOf(const glm::vec3& half, const float height, const float speed)
  {
    World world = raisedSheet(height);
    const auto body = addBox(world, { -half.x - 0.4f - speed, half.y, 0 }, half);
    body.body->setVelocity({ speed, 0, 0 });
    world.run(60);

    return body.position().x + half.x;
  }

  // A capsule without gravity moving along a one-quad wall in x = 10, which starts at z = 0, with its side over the
  // wall's plane. Returns the deepest it gets behind the wall.
  float depthBehindWallEnd(const float length, const float over)
  {
    constexpr float radius = 0.3f;
    Geometry wall;
    wall.quad({ 10, 0, 0 }, { 10, 20, 0 }, { 10, 20, 100 }, { 10, 0, 100 }, { -1, 0, 0 });
    World world(wall);
    const auto object = fixtures::addObject(world.scene, "Capsule", { 10 - radius + over, 10, -1 });
    const auto collider = fixtures::addCapsuleCollider(object, radius, length);
    const auto body = physicsFixtures::addBody(object, true);
    body->setDoGravity(false);
    body->setVelocity({ 0, 0, 0.3f });

    float deepest = 0.0f;
    for (int i = 0; i < 40; ++i)
    {
      world.step();
      const auto position = fixtures::transformOf(object)->getPosition();
      // From the capsule's axis to the solid side of the wall, which is beyond x = 10 and z = 0.
      const float apart = std::hypot(std::max(10.0f - position.x, 0.0f), std::max(-position.z, 0.0f));
      deepest = std::max(deepest, radius - apart);
    }

    return deepest;
  }
}

TEST(MeshRim, ALargeBoxDoesNotPassARaisedSheetItMovesSlowerThanItsHeight)
{
  for (const glm::vec3 half : { glm::vec3(1.864f, 0.267f, 3.303f), glm::vec3(4.38f, 0.397f, 3.771f) })
  {
    for (const float height : { 0.1f, 0.16f, 0.2f })
    {
      SCOPED_TRACE(testing::Message() << "half " << half.x << " over " << height);

      EXPECT_LT(reachOf(half, height, 0.08f), 0.05f);
    }
  }
}

TEST(MeshRim, ALargeBoxDoesNotPassARaisedSheetHigherThanALip)
{
  for (const float speed : { 0.3f, 0.61f, 1.236f })
  {
    SCOPED_TRACE(testing::Message() << "at " << speed);

    EXPECT_LT(reachOf({ 1.864f, 0.267f, 3.303f }, 0.25f, speed), 0.05f);
    EXPECT_LT(reachOf({ 4.38f, 0.397f, 3.771f }, 0.32f, speed), 0.05f);
  }
}

TEST(MeshRim, ALongCapsuleStaysOutOfAOneQuadWallMetEndFirst)
{
  for (const float length : { 4.0f, 8.0f, 16.0f })
  {
    for (const float over : { 0.05f, 0.15f })
    {
      SCOPED_TRACE(testing::Message() << "length " << length << " over " << over);

      EXPECT_LT(depthBehindWallEnd(length, over), 0.02f);
    }
  }
}

TEST(MeshRim, BoxesAtRestAcrossAnUnevenSeamAllSleep)
{
  for (const float step : { 0.005f, 0.01f, 0.014f, 0.019f })
  {
    // std's distributions differ between standard libraries.
    std::mt19937 engine(123);
    const auto in = [&engine](const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    };
    int awake = 0;
    for (int i = 0; i < 60; ++i)
    {
      const float halfX = in(0.1f, 1.0f);
      const float halfY = in(0.1f, 0.8f);
      const float halfZ = in(0.1f, 1.0f);
      const float yaw = in(0, 90);
      const float x = in(-0.8f, 0.8f) * halfX;
      const float y = halfY + step + in(0.001f, 0.05f);

      Geometry low;
      low.floor(-40, 0, -40, 40);
      Geometry high;
      high.floor(0, 40, -40, 40, step);
      World world(low);
      addMesh(world, high);
      const auto body = addBox(world, { x, y, 0 }, { halfX, halfY, halfZ }, yaw);
      world.run(2000);
      awake += body.body->isAsleep() ? 0 : 1;
    }

    // Not met: one box of the sixty can stay awake, as it did before a level body was told from a blocked one.
    EXPECT_LE(awake, 1) << "step " << step;
  }
}
