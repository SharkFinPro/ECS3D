#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "Log.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "RingBufferSink.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "assets/PhysicsMaterial.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::addObject;
  using fixtures::positionOf;
  using fixtures::transformOf;
  using physicsFixtures::addBody;

  constexpr float tick = 1.0f / 50.0f;
  constexpr int ticksPerSecond = 50;

  const auto ice = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000001").value();
  const auto rough = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000002").value();
  const auto rubber = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000003").value();
  const auto wax = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000004").value();

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<Collider> collider;

    [[nodiscard]] glm::vec3 position() const
    {
      return positionOf(object);
    }
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    AssetRegistry assets;
    std::shared_ptr<PhysicsMaterialTable> table = std::make_shared<PhysicsMaterialTable>();

    World()
    {
      collisions.setMaterialSources(table);
      set(ice, "Ice", 0.02f, 0.0f);
      set(rough, "Rough", 2.0f, 0.0f);
      set(rubber, "Rubber", 0.5f, 0.8f);
    }

    void set(const uuids::uuid& uuid, const std::string& name, const float friction, const float bounciness)
    {
      assets.registerAsset({ .uuid = uuid, .type = AssetType::PhysicsMaterial, .path = name,
                             .body = PhysicsMaterial{ friction, bounciness }.serialize().dump() });
    }

    // A static box whose top is the plane through the origin, turned about z.
    std::shared_ptr<Collider> addFloor(const float degrees = 0.0f)
    {
      const auto object = addObject(scene, "Floor", { 0, -1, 0 }, { 200, 1, 20 });
      transformOf(object)->setRotation({ 0, 0, degrees });

      return fixtures::addBoxCollider(object);
    }

    // The same floor as a static mesh of two triangles.
    std::shared_ptr<Collider> addMeshFloor()
    {
      const auto object = addObject(scene, "Floor");
      auto collider = std::make_shared<StaticMeshCollider>();
      object->addComponent(collider);
      EXPECT_TRUE(collider->setMesh({ { -200, 0, -20 }, { -200, 0, 20 }, { 200, 0, -20 }, { 200, 0, 20 } },
                                    { 0, 1, 2, 2, 1, 3 }));

      return collider;
    }

    // Two units a side.
    Body box(const glm::vec3& position, const float friction, const float degrees = 0.0f)
    {
      const auto object = addObject(scene, "Box", position, glm::vec3(1));
      transformOf(object)->setRotation({ 0, 0, degrees });
      const auto collider = fixtures::addBoxCollider(object);
      const auto body = addBody(object, true);
      body->setFriction(friction);

      return { object, body, collider };
    }

    Body ball(const glm::vec3& position)
    {
      const auto object = addObject(scene, "Ball", position);
      const auto collider = fixtures::addSphereCollider(object, 1.0f);

      return { object, addBody(object, true), collider };
    }

    void step()
    {
      table->refresh(assets);
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }

    void run(const int ticks)
    {
      for (int i = 0; i < ticks; ++i)
      {
        step();
      }
    }
  };

  // How far a box sent along a level floor slides before it stops.
  float slideDistance(World& world, const Body& box)
  {
    world.run(ticksPerSecond);
    const float start = box.position().x;
    box.body->setVelocity({ 20.0f * tick, 0, 0 });
    world.run(20 * ticksPerSecond);

    return box.position().x - start;
  }

  // v^2 / (2 mu g), at 49.05 units per second squared, from 20 units a second.
  float expectedSlide(const float friction)
  {
    return 20.0f * 20.0f / (2.0f * friction * 49.05f);
  }
}

TEST(PhysicsMaterialContact, ABoxOfIceSlidesDownARampARoughOneStaysOn)
{
  World world;
  world.addFloor(20.0f);
  const glm::vec3 up(-std::sin(glm::radians(20.0f)), std::cos(glm::radians(20.0f)), 0.0f);
  const auto slippery = world.box(up + glm::vec3(0, 0, -5), 1.0f, 20.0f);
  const auto plain = world.box(up + glm::vec3(0, 0, 5), 1.0f, 20.0f);
  slippery.collider->setMaterial(ice);

  const float slipperyStart = slippery.position().x;
  const float plainStart = plain.position().x;
  world.run(2 * ticksPerSecond);

  EXPECT_LT(slippery.position().x, slipperyStart - 10.0f);
  EXPECT_NEAR(plain.position().x, plainStart, 0.1f);
}

TEST(PhysicsMaterialContact, AStaticSideTakesPartOnlyWithAMaterial)
{
  struct Case {
    const char* what;
    bool onBox;
    bool onFloor;
    // The pair's.
    float friction;
  };

  // The body's friction is 0.5, the floor's material and the box's both 0.08.
  for (const auto& sample : {
         Case{ "neither", false, false, 0.5f }, Case{ "floor", false, true, std::sqrt(0.5f * 0.08f) },
         Case{ "box", true, false, 0.08f }, Case{ "both", true, true, 0.08f } })
  {
    SCOPED_TRACE(sample.what);
    World world;
    world.set(wax, "Wax", 0.08f, 0.0f);
    const auto floor = world.addFloor();
    const auto box = world.box({ -40, 1, 0 }, 0.5f);
    box.collider->setMaterial(sample.onBox ? wax : uuids::uuid{});
    floor->setMaterial(sample.onFloor ? wax : uuids::uuid{});

    const float expected = expectedSlide(sample.friction);
    EXPECT_NEAR(slideDistance(world, box), expected, 0.08f * expected);
  }
}

TEST(PhysicsMaterialContact, ABodyWithAMaterialMixesWithOneWithout)
{
  World world;
  world.addFloor()->setMaterial(rough);
  // Two boxes on the rough floor, a plain one of friction 0.125 and one of ice.
  const auto plain = world.box({ -40, 1, -5 }, 0.125f);
  const auto iced = world.box({ -40, 1, 5 }, 0.125f);
  iced.collider->setMaterial(ice);

  world.run(ticksPerSecond);
  plain.body->setVelocity({ 20.0f * tick, 0, 0 });
  iced.body->setVelocity({ 20.0f * tick, 0, 0 });
  const float start = plain.position().x;
  world.run(20 * ticksPerSecond);

  // sqrt(0.125 * 2) and sqrt(0.02 * 2).
  EXPECT_NEAR(plain.position().x - start, expectedSlide(0.5f), 0.08f * expectedSlide(0.5f));
  EXPECT_NEAR(iced.position().x - start, expectedSlide(0.2f), 0.08f * expectedSlide(0.2f));
}

TEST(PhysicsMaterialContact, TheMaterialsBouncinessReplacesTheCollidersAndTheLargerCounts)
{
  World world;
  const auto floor = world.addFloor();
  floor->setMaterial(rough);
  floor->setBounciness(1.0f);
  const auto dull = world.ball({ -20, 11, 0 });
  dull.collider->setBounciness(1.0f);
  dull.collider->setMaterial(rough);
  const auto lively = world.ball({ 20, 11, 0 });
  lively.collider->setMaterial(rubber);

  float dullHighest = 0.0f;
  float livelyHighest = 0.0f;
  for (int i = 0; i < 3 * ticksPerSecond; ++i)
  {
    world.step();
    // Past the first landing.
    if (i > 40)
    {
      dullHighest = std::max(dullHighest, dull.position().y);
      livelyHighest = std::max(livelyHighest, lively.position().y);
    }
  }

  EXPECT_LT(dullHighest, 1.1f);
  EXPECT_GT(livelyHighest, 5.0f);
}

TEST(PhysicsMaterialContact, EditingTheAssetMovesEveryUserTheNextTickAndWakesThem)
{
  World world;
  world.addFloor(20.0f);
  const glm::vec3 up(-std::sin(glm::radians(20.0f)), std::cos(glm::radians(20.0f)), 0.0f);
  std::vector<Body> users;
  for (const float z : { -6.0f, 0.0f, 6.0f })
  {
    users.push_back(world.box(up + glm::vec3(0, 0, z), 0.0f, 20.0f));
    users.back().collider->setMaterial(rough);
  }
  const auto other = world.box(up + glm::vec3(30.0f * up.y, -30.0f * up.x, 0), 2.0f, 20.0f);
  world.run(3 * ticksPerSecond);
  for (const auto& user : users)
  {
    ASSERT_TRUE(user.body->isAsleep());
  }
  ASSERT_TRUE(other.body->isAsleep());

  // An edit of an asset none of them uses changes nothing.
  world.set(rubber, "Rubber", 0.1f, 0.1f);
  world.step();
  EXPECT_TRUE(users[0].body->isAsleep());

  world.set(rough, "Rough", 0.02f, 0.0f);
  world.step();
  for (const auto& user : users)
  {
    EXPECT_FALSE(user.body->isAsleep());
    // One tick of gravity down the slope, which friction of 2 would have held entirely.
    EXPECT_LT(user.body->getVelocity().x, -0.005f);
  }
  EXPECT_TRUE(other.body->isAsleep());
}

TEST(PhysicsMaterialContact, EditingTheGroundsAssetWakesWhatRestsOnIt)
{
  World world;
  const auto floor = world.addFloor(20.0f);
  floor->setMaterial(rough);
  const glm::vec3 up(-std::sin(glm::radians(20.0f)), std::cos(glm::radians(20.0f)), 0.0f);
  const auto box = world.box(up, 2.0f, 20.0f);
  world.run(3 * ticksPerSecond);
  ASSERT_TRUE(box.body->isAsleep());

  world.set(rough, "Rough", 0.02f, 0.0f);
  world.run(5);

  EXPECT_FALSE(box.body->isAsleep());
  // Four ticks of gravity down the slope, which friction of 2 would have held entirely.
  EXPECT_LT(box.body->getVelocity().x, -0.008f);
}

TEST(PhysicsMaterialContact, ARemovedAssetCountsAsNoneAndIsReportedOnceUntilItReturns)
{
  World world;
  world.addFloor();
  const auto box = world.box({ -40, 1, 0 }, 0.5f);
  box.collider->setMaterial(ice);

  const auto sink = std::make_shared<RingBufferSink>();
  Log::addSink(sink);
  world.assets.removeAsset(ice);
  const float without = slideDistance(world, box);
  Log::removeSink(sink);

  EXPECT_NEAR(without, expectedSlide(0.5f), 0.08f * expectedSlide(0.5f));
  const auto entries = sink->snapshot();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].category, LogCategory::physics);
  EXPECT_NE(entries[0].message.find(uuids::to_string(ice)), std::string::npos);

  // As an undo of the delete does.
  world.set(ice, "Ice", 0.02f, 0.0f);
  box.body->setVelocity({ 20.0f * tick, 0, 0 });
  const float start = box.position().x;
  world.run(ticksPerSecond);
  EXPECT_GT(box.position().x - start, 18.0f);
}

TEST(PhysicsMaterialContact, AStaticMeshsMaterialSetsItsFrictionAsABoxFloorsDoes)
{
  for (const auto& material : { ice, rough })
  {
    World onBox;
    onBox.addFloor()->setMaterial(material);
    World onMesh;
    onMesh.addMeshFloor()->setMaterial(material);

    const float wanted = slideDistance(onBox, onBox.box({ 0, 1, 0 }, 0.5f));

    EXPECT_NEAR(slideDistance(onMesh, onMesh.box({ 0, 1, 0 }, 0.5f)), wanted, 0.05f * wanted);
  }
}

TEST(PhysicsMaterialContact, ABallBouncesOffARubberStaticMesh)
{
  World world;
  world.addMeshFloor()->setMaterial(rubber);
  const Body ball = world.ball({ 0, 6, 0 });

  float highestSpeedUp = 0.0f;
  for (int i = 0; i < 2 * ticksPerSecond; ++i)
  {
    world.step();
    highestSpeedUp = std::max(highestSpeedUp, ball.body->getVelocity().y);
  }

  EXPECT_GT(highestSpeedUp, 0.2f);
}
