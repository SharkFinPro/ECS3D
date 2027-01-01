#include "KinematicFixtures.h"
#include "assets/AssetRegistry.h"
#include "assets/PhysicsMaterial.h"
#include "objects/components/collisions/Collider.h"
#include "terrain/TerrainStore.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <memory>
#include <vector>

// Who sleeps on or beside a kinematic body, and what wakes them.
namespace {
  using fixtures::transformOf;
  using namespace hingeFixtures;
  using namespace kinematicFixtures;
}

TEST(RigidBodyKinematic, RidersSleepOnAStillOneAndWakeWhenItMovesOrGoes)
{
  for (const float speed : { -2.0f, 2.0f })
  {
    SCOPED_TRACE(speed);
    Elevator elevator;
    elevator.world.run(100);
    for (const auto& rider : elevator.riders)
    {
      ASSERT_TRUE(rider.body->isAsleep());
    }
    const auto resting = heightsAbove(elevator.platform, elevator.riders);

    drive(elevator.platform, { 0, speed, 0 });

    EXPECT_LT(worstHeightChange(elevator.world, elevator.platform, elevator.riders, resting, 100), 0.05f);
    for (const auto& rider : elevator.riders)
    {
      EXPECT_FALSE(rider.body->isAsleep());
    }
  }
}

TEST(RigidBodyKinematic, RidersWakeWhenItIsTeleportedAwayOrStopsBeingKinematic)
{
  Elevator teleported;
  Elevator freed;
  teleported.world.run(100);
  freed.world.run(100);
  ASSERT_TRUE(teleported.riders.front().body->isAsleep());
  ASSERT_TRUE(freed.riders.front().body->isAsleep());

  transformOf(teleported.platform.object)->moveWorld({ 0, -50, 0 });
  freed.platform.body->setKinematic(false);
  teleported.world.run(25);
  freed.world.run(25);

  EXPECT_LT(teleported.riders.front().position().y, 0.0f);
  EXPECT_FALSE(freed.riders.front().body->isAsleep());
  EXPECT_LT(freed.platform.position().y, -1.0f);
}

TEST(RigidBodyKinematic, WhatASlowOneCarriesStaysAwake)
{
  Elevator elevator;
  elevator.world.run(100);
  ASSERT_TRUE(elevator.riders.front().body->isAsleep());

  // Slower than what counts as moving for a body that could sleep.
  drive(elevator.platform, { 0, 0.02f, 0 });
  elevator.world.run(2);

  for (int i = 0; i < 60; ++i)
  {
    elevator.world.step();
    for (const auto& rider : elevator.riders)
    {
      ASSERT_FALSE(rider.body->isAsleep());
    }
  }
}

TEST(RigidBodyKinematic, StacksOnOneStillPlatformSleepAndWakeOnTheirOwn)
{
  Elevator elevator;
  elevator.world.run(100);
  ASSERT_TRUE(elevator.riders[0].body->isAsleep());
  ASSERT_TRUE(elevator.riders[2].body->isAsleep());

  elevator.riders[0].body->setVelocity({ 0, 0.1f, 0 });
  elevator.world.step();

  EXPECT_FALSE(elevator.riders[0].body->isAsleep());
  EXPECT_TRUE(elevator.riders[2].body->isAsleep());
  EXPECT_TRUE(elevator.riders[4].body->isAsleep());
}

TEST(RigidBodyKinematic, ASleeperMadeKinematicStaysWhereItIsAndDoesSoAsDynamicAgain)
{
  for (const bool asleep : { true, false })
  {
    World world;
    const auto low = cube(world, "Low", { 0, 0.5f, 0 });
    const auto high = cube(world, "High", { 0, 1.5f, 0 });
    world.run(asleep ? 100 : 5);
    ASSERT_EQ(low.body->isAsleep(), asleep);
    const float lowest = low.position().y;
    const float highest = high.position().y;

    for (const bool kinematic : { true, false })
    {
      low.body->setKinematic(kinematic);
      world.run(100);

      EXPECT_NEAR(low.position().y, lowest, 0.01f) << asleep << kinematic;
      EXPECT_NEAR(high.position().y, highest, 0.01f) << asleep << kinematic;
      EXPECT_NEAR(glm::length(low.speed()), 0.0f, 0.05f) << asleep << kinematic;
    }
  }
}

TEST(RigidBodyKinematic, ASleeperHingedToAMovingOneWakesInTheSameTick)
{
  World world;
  const auto owner = cube(world, "Owner", { 0, 0.5f, 0 });
  const auto platform = platformIn(world, { 1, 0.25f, 1 }, { 10, 0.5f, 0 });
  hinge(owner, platform.object->getUUID(), { 0, 0, 0 }, { 0, 0, 1 });
  world.run(100);
  ASSERT_TRUE(owner.body->isAsleep());

  drive(platform, { 0, 1, 0 });
  world.step();

  EXPECT_FALSE(owner.body->isAsleep());
}

TEST(RigidBodyKinematic, ASleeperHangingFromOneThatIsTeleportedWakes)
{
  World world(false);
  const auto carrier = Part{ fixtures::addObject(world.scene, "Carrier"), nullptr };
  fixtures::addRigidBody(carrier.object)->setKinematic(true);
  const auto arm = cube(world, "Arm", { 0, -2, 0 });
  hinge(carrier, arm.object->getUUID(), { 0, 0, 0 }, { 0, 0, 1 });
  world.run(100);
  ASSERT_TRUE(arm.body->isAsleep());

  transformOf(carrier.object)->moveWorld({ 10, 0, 0 });
  world.step();

  EXPECT_FALSE(arm.body->isAsleep());
}

TEST(RigidBodyKinematic, ASleeperOnAStillOneWakesWhenItsMaterialChanges)
{
  const auto uuid = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000001").value();
  AssetRegistry assets;
  const auto set = [&assets, &uuid](const float friction)
  {
    assets.registerAsset({ .uuid = uuid, .type = AssetType::PhysicsMaterial, .path = "Surface",
                           .body = PhysicsMaterial{ friction, 0.0f }.serialize().dump() });
  };
  set(1.0f);
  const auto table = std::make_shared<PhysicsMaterialTable>();
  table->refresh(assets);
  World world(false);
  world.collisions.setMaterialSources(table, std::make_shared<terrain::TerrainStore>());
  const auto platform = platformIn(world);
  platform.object->getComponent<Collider>(ComponentType::collider)->setMaterial(uuid);
  const auto box = cube(world, "Box", { 0, 1, 0 });
  world.run(100);
  ASSERT_TRUE(box.body->isAsleep());

  set(0.0f);
  table->refresh(assets);
  world.step();

  EXPECT_FALSE(box.body->isAsleep());
}

TEST(RigidBodyKinematic, AMovingTriggerWakesNothing)
{
  for (const bool trigger : { true, false })
  {
    World world;
    const auto sleeper = cube(world, "Sleeper", { 0, 0.5f, 0 });
    const auto platform = platformIn(world, { 1, 0.25f, 1 }, { 0, 1.3f, 0 });
    platform.object->getComponent<Collider>(ComponentType::collider)->setIsTrigger(trigger);
    world.run(100);
    sleeper.body->sleep(transformOf(sleeper.object)->getWorldUpdateID(), 1);

    drive(platform, { 0.5f, 0, 0 });
    world.run(3);

    EXPECT_EQ(sleeper.body->isAsleep(), trigger);
  }
}

TEST(RigidBodyKinematic, OfManySleepersAMovingOneWakesThoseItReachesHoweverWideTheyAre)
{
  World world;
  // Reaches under the platform from far to its left.
  const auto beam = world.box("Beam", { -6, 0.5f, 0 }, { 8, 0.5f, 0.5f }, 4.0f);
  const auto near = cube(world, "Near", { 3.6f, 0.5f, 0 });
  const auto left = cube(world, "Left", { -30, 0.5f, 0 });
  const auto right = cube(world, "Right", { 30, 0.5f, 0 });
  const auto platform = platformIn(world, { 1, 0.25f, 1 }, { 2, 1.3f, 0 });
  world.run(150);
  for (const auto* part : { &beam, &near, &left, &right })
  {
    ASSERT_TRUE(part->body->isAsleep());
  }

  drive(platform, { 0.5f, 0, 0 });
  world.run(3);

  EXPECT_FALSE(beam.body->isAsleep());
  EXPECT_FALSE(near.body->isAsleep());
  EXPECT_TRUE(left.body->isAsleep());
  EXPECT_TRUE(right.body->isAsleep());
}
