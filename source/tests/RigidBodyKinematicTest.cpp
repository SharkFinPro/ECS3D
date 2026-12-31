#include "HingeJointFixtures.h"
#include "KinematicMotion.h"
#include "objects/ConstantMotionRunner.h"
#include "objects/components/ConstantMotion.h"
#include "objects/components/collisions/Collider.h"
#include "bindings/BindingContext.h"
#include "bindings/RigidBodyBindings.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  using fixtures::addObject;
  using fixtures::expectNear;
  using fixtures::transformOf;
  using namespace hingeFixtures;

  // The platform's top is at y = 0.5.
  Part platformIn(World& world, const glm::vec3& halfExtents = { 6, 0.5f, 6 }, const glm::vec3& position = { 0, 0, 0 })
  {
    auto part = world.box("Platform", position, halfExtents, 10.0f);
    part.body->setKinematic(true);

    return part;
  }

  // In units a second, as a script or file leaves it in the body.
  void drive(const Part& part, const glm::vec3& unitsPerSecond)
  {
    part.body->setVelocity(unitsPerSecond * tick);
  }

  Part cube(World& world, const std::string& name, const glm::vec3& position)
  {
    return world.box(name, position, glm::vec3(0.5f), 2.0f);
  }

  // A box, a ball and a stack of three standing on the platform.
  std::vector<Part> ridersOn(World& world)
  {
    return { cube(world, "Box", { -3, 1.0f, 0 }), world.wheel("Ball", { 0, 1.0f, 0 }, 2.0f),
             cube(world, "Low", { 3, 1.0f, 0 }), cube(world, "Middle", { 3, 2.0f, 0 }),
             cube(world, "High", { 3, 3.0f, 0 }) };
  }

  std::vector<float> heightsAbove(const Part& platform, const std::vector<Part>& riders)
  {
    std::vector<float> heights;
    for (const auto& rider : riders)
    {
      heights.push_back(rider.position().y - platform.position().y);
    }

    return heights;
  }

  // The most any rider's height over the platform differs from before, over the ticks.
  float worstHeightChange(World& world, const Part& platform, const std::vector<Part>& riders,
                          const std::vector<float>& before, const int ticks)
  {
    float worst = 0.0f;
    for (int i = 0; i < ticks; ++i)
    {
      world.step();
      const auto now = heightsAbove(platform, riders);
      for (size_t r = 0; r < now.size(); ++r)
      {
        worst = std::max(worst, std::fabs(now[r] - before[r]));
      }
    }

    return worst;
  }

  struct Elevator {
    World world{ false };
    Part platform = platformIn(world);
    std::vector<Part> riders = ridersOn(world);

    Elevator()
    {
      world.run(50);
    }
  };
}

TEST(RigidBodyKinematic, ForcesGravityContactsLocksAndDampingLeaveItAsItsOwnerHasIt)
{
  World world(false);
  const auto platform = platformIn(world);
  platform.body->setLockedMovement(axisLock::all);
  platform.body->setLockedRotation(axisLock::all);
  platform.body->setLinearDamping(5.0f);
  platform.body->setCenterOfMass({ 3, 0, 0 });
  drive(platform, { 1, 2, 3 });
  platform.body->addPendingForce({ 100, 100, 100 }, { 1, 0, 0 }, ForceMode::velocityChange);
  const auto heavy = world.box("Heavy", { 0, 2, 0 }, glm::vec3(0.5f), 1000.0f);

  world.run(101);

  // A velocity moves it from the step after it is first seen.
  expectNear(platform.position(), glm::vec3(1, 2, 3) * (100.0f * tick), 1e-3f);
  expectNear(platform.body->getVelocity(), glm::vec3(1, 2, 3) * tick, 1e-6f);
  EXPECT_EQ(platform.body->getAngularVelocity(), glm::vec3(0));
  EXPECT_FALSE(platform.body->isFalling());
  EXPECT_NEAR(heavy.position().y - platform.position().y, 1.0f, 0.01f);
}

TEST(RigidBodyKinematic, TurnsAboutItsTransformWhateverItsCenterOfMass)
{
  World world(false);
  const auto platform = platformIn(world);
  platform.body->setCenterOfMass({ 1, 0, 0 });
  platform.body->setAngularVelocity({ 0, 90, 0 });

  world.run(51);

  expectNear(platform.position(), { 0, 0, 0 }, 1e-5f);
  expectNear(platform.orientation() * glm::vec3(1, 0, 0), { 0, 0, -1 }, 1e-3f);
}

TEST(RigidBodyKinematic, CarriesRidersUpAndDownAtTheirHeight)
{
  for (const float speed : { 2.0f, -2.0f, 10.0f, -10.0f })
  {
    SCOPED_TRACE(speed);
    Elevator elevator;
    const auto resting = heightsAbove(elevator.platform, elevator.riders);

    drive(elevator.platform, { 0, speed, 0 });
    elevator.world.run(75);

    EXPECT_LT(worstHeightChange(elevator.world, elevator.platform, elevator.riders, resting, 100), 0.01f);
    for (const auto& rider : elevator.riders)
    {
      EXPECT_NEAR(rider.speed().y, speed, 0.05f);
      EXPECT_FALSE(rider.body->isFalling());
    }
  }
}

TEST(RigidBodyKinematic, KeepsRidersOnAsItSpeedsUpAndSlowsGentlerThanGravity)
{
  for (const float direction : { 1.0f, -1.0f })
  {
    SCOPED_TRACE(direction);
    Elevator elevator;
    const auto resting = heightsAbove(elevator.platform, elevator.riders);

    // 20 units a second each second, up to 10 and back to none.
    float worst = 0.0f;
    for (int i = 1; i <= 75; ++i)
    {
      const int step = i <= 25 ? i : (i <= 50 ? 25 : 75 - i);
      drive(elevator.platform, { 0, direction * 0.4f * static_cast<float>(step), 0 });
      worst = std::max(worst, worstHeightChange(elevator.world, elevator.platform, elevator.riders, resting, 1));
    }
    worst = std::max(worst, worstHeightChange(elevator.world, elevator.platform, elevator.riders, resting, 50));

    EXPECT_LT(worst, 0.01f);
  }
}

TEST(RigidBodyKinematic, ARiderKeepsItsMomentumWhenThePlatformStopsDeadAndLandsWithoutBouncing)
{
  Elevator elevator;
  const auto resting = heightsAbove(elevator.platform, elevator.riders);
  drive(elevator.platform, { 0, 10, 0 });
  elevator.world.run(75);

  drive(elevator.platform, { 0, 0, 0 });
  const float thrown = worstHeightChange(elevator.world, elevator.platform, elevator.riders, resting, 150);

  // 10 units a second carries about 10 * 10 / (2 * 49) = 1 unit on.
  EXPECT_GT(thrown, 0.8f);
  EXPECT_LT(worstHeightChange(elevator.world, elevator.platform, elevator.riders, resting, 50), 0.02f);
}

TEST(RigidBodyKinematic, FrictionCarriesABoxSidewaysUpToItsLimit)
{
  World world(false);
  const auto platform = platformIn(world, { 40, 0.5f, 6 });
  const auto box = cube(world, "Box", { 0, 1, 0 });
  world.run(50);

  // 10 units a second each second is well under 0.5 * 49.
  for (int i = 1; i <= 25; ++i)
  {
    drive(platform, { 0.2f * static_cast<float>(i), 0, 0 });
    world.step();
  }
  world.run(25);
  const float offset = box.position().x - platform.position().x;
  world.run(100);

  EXPECT_NEAR(box.position().x - platform.position().x, offset, 0.01f);
  EXPECT_LT(std::fabs(offset), 0.3f);
  EXPECT_NEAR(box.speed().x, 5.0f, 0.01f);

  // All at once the box is left behind until friction catches it up.
  const float before = box.position().x - platform.position().x;
  drive(platform, { 25, 0, 0 });
  world.run(100);

  EXPECT_LT(box.position().x - platform.position().x, before - 4.0f);
  EXPECT_NEAR(box.speed().x, 25.0f, 0.1f);
}

TEST(RigidBodyKinematic, ATurntableCarriesABoxAtItsRim)
{
  World world(false);
  const auto platform = platformIn(world);
  const auto box = cube(world, "Box", { 4, 1, 0 });
  world.run(50);
  platform.body->setAngularVelocity({ 0, 90, 0 });
  world.run(25);
  const auto local = glm::inverse(platform.orientation()) * (box.position() - platform.position());

  world.run(400);

  const auto after = glm::inverse(platform.orientation()) * (box.position() - platform.position());
  expectNear(after, local, 0.05f);
  EXPECT_NEAR(box.body->getAngularVelocity().y, 90.0f, 0.5f);
}

TEST(RigidBodyKinematic, PushesARowOfBoxesWithoutBeingSlowedOrEnteringThem)
{
  World world;
  const auto pusher = platformIn(world, { 0.5f, 1, 2 }, { -4, 1.05f, 0 });
  const std::vector<Part> row{ cube(world, "A", { -2, 0.5f, 0 }), cube(world, "B", { -0.8f, 0.5f, 0 }),
                               cube(world, "C", { 0.4f, 0.5f, 0 }) };
  drive(pusher, { 4, 0, 0 });

  world.run(201);

  EXPECT_NEAR(pusher.position().x, 12.0f, 1e-3f);
  float behind = pusher.position().x;
  float room = 1.0f;
  for (const auto& box : row)
  {
    EXPECT_GT(box.position().x - behind, room - 0.02f);
    EXPECT_LT(std::fabs(box.position().z), 0.5f);
    behind = box.position().x;
  }
}

TEST(RigidBodyKinematic, AScriptWritingItsTransformCarriesAsAVelocityDoes)
{
  World driven(false);
  World written(false);
  const auto drivenPlatform = platformIn(driven);
  const auto writtenPlatform = platformIn(written);
  const auto drivenBox = cube(driven, "Box", { 0, 1, 0 });
  const auto writtenBox = cube(written, "Box", { 0, 1, 0 });
  driven.run(50);
  written.run(50);

  const glm::vec3 perSecond(3, 2, 0);
  drive(drivenPlatform, perSecond);
  for (int i = 0; i < 100; ++i)
  {
    driven.step();
    transformOf(writtenPlatform.object)->moveWorld(perSecond * tick);
    written.step();
  }

  // A written move is felt once it has happened, so the box trails it by the tick it started in.
  const auto drivenOffset = drivenBox.position() - drivenPlatform.position();
  const auto writtenOffset = writtenBox.position() - writtenPlatform.position();
  expectNear(writtenOffset, drivenOffset - glm::vec3(3 * tick, 0, 0), 0.02f);
  expectNear(writtenBox.speed(), perSecond, 0.05f);
}

TEST(RigidBodyKinematic, ATeleportFlingsNothingAndAWriteWithinTheLimitCarries)
{
  World world(false);
  const auto platform = platformIn(world, { 40, 0.5f, 40 });
  const auto box = cube(world, "Box", { 0, 1, 0 });
  world.run(50);

  // The limit is 40 meters a second, 4 units a tick. Friction takes a tick's worth of what is carried.
  transformOf(platform.object)->moveWorld({ 3.9f, 0, 0 });
  world.step();
  EXPECT_GT(box.speed().x, 0.3f);

  world.run(100);
  transformOf(platform.object)->moveWorld({ 4.1f, 0, 0 });
  world.step();
  EXPECT_LT(glm::length(box.speed()), 0.05f);

  transformOf(platform.object)->setRotation({ 0, 120, 0 });
  world.step();
  EXPECT_LT(glm::length(box.speed()), 0.05f);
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

TEST(RigidBodyKinematic, CrushingABoxAgainstTheFloorStaysFinite)
{
  World world;
  const auto press = platformIn(world, { 2, 0.5f, 2 }, { 0, 3, 0 });
  const auto box = cube(world, "Box", { 0, 0.5f, 0 });
  world.run(20);
  drive(press, { 0, -2, 0 });

  world.run(75);

  EXPECT_LT(press.position().y, 1.0f);
  EXPECT_TRUE(std::isfinite(glm::length(box.position())));
  EXPECT_LT(glm::length(box.position()), 20.0f);
  EXPECT_LT(glm::length(box.speed()), 60.0f);
}

TEST(RigidBodyKinematic, ASlantedPressSqueezesARestingBallOutAside)
{
  World world;
  const auto press = platformIn(world, { 2, 0.3f, 2 }, { 0, 3, 0 });
  transformOf(press.object)->setRotation({ 0, 0, 25 });
  const auto ball = world.wheel("Ball", { 0, 0.5f, 0 }, 1.0f);
  press.body->setFriction(0.0f);
  ball.body->setFriction(0.0f);
  world.run(20);
  drive(press, { 0, -2, 0 });

  world.run(55);

  // The wedge moves it aside at the press speed over the tangent of the slant.
  EXPECT_NEAR(ball.speed().x, 2.0f / std::tan(glm::radians(25.0f)), 0.3f);
  EXPECT_GT(ball.position().y, 0.49f);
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

TEST(RigidBodyKinematic, AHingeToItFollows)
{
  World world(false);
  const auto arm = platformIn(world, { 1, 0.2f, 0.2f });
  const auto bob = cube(world, "Bob", { 0, -2, 0 });
  hinge(bob, arm.object->getUUID(), { 0, 4, 0 }, { 0, 0, 1 });
  world.run(100);
  ASSERT_TRUE(bob.body->isAsleep());

  drive(arm, { 2, 1, 0 });
  world.run(200);

  const auto pivot = bob.position() + bob.orientation() * (glm::vec3(0.5f) * glm::vec3(0, 4, 0));
  expectNear(pivot - arm.position(), { 0, 0, 0 }, 0.02f);
  EXPECT_FALSE(bob.body->isAsleep());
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

TEST(RigidBodyKinematic, TwoRunsOfTheSameSceneMatchBitForBit)
{
  const auto run = []
  {
    Elevator elevator;
    drive(elevator.platform, { 2, 3, 1 });
    elevator.platform.body->setAngularVelocity({ 0, 45, 0 });
    elevator.world.run(100);

    std::vector<glm::vec3> positions;
    for (const auto& rider : elevator.riders)
    {
      positions.push_back(rider.position());
    }

    return positions;
  };

  EXPECT_EQ(run(), run());
}

TEST(RigidBodyKinematic, AFastPusherDoesNotPassThroughAThinBody)
{
  World world(false);
  const auto pusher = platformIn(world, { 0.5f, 2, 2 }, { -10, 0, 0 });
  const auto pane = world.box("Pane", { 0, 0, 0 }, { 0.05f, 1, 1 }, 1.0f);
  pane.body->setDoGravity(false);
  drive(pusher, { 100, 0, 0 });

  world.run(25);

  EXPECT_GT(pusher.position().x, 30.0f);
  EXPECT_GT(pane.position().x, pusher.position().x + 0.5f);
}

TEST(RigidBodyKinematic, AFastBodyDoesNotPassThroughAMovingThinPlatform)
{
  World world(false);
  const auto wall = platformIn(world, { 0.05f, 4, 4 }, { 4, 0, 0 });
  const auto ball = world.wheel("Ball", { -4, 0, 0 }, 1.0f);
  ball.body->setDoGravity(false);
  drive(wall, { -10, 0, 0 });
  ball.body->setVelocity({ 100 * tick, 0, 0 });

  world.run(25);

  EXPECT_LT(ball.position().x, wall.position().x);
  EXPECT_NEAR(ball.speed().x, -10.0f, 0.1f);
}

TEST(RigidBodyKinematic, ATurningPaddleHitsABallOutOfItsWay)
{
  World world;
  const auto paddle = platformIn(world, { 3, 0.5f, 0.2f }, { 0, 0.55f, 0 });
  const auto ball = world.wheel("Ball", { 2.5f, 0.5f, -1.0f }, 1.0f);
  paddle.body->setAngularVelocity({ 0, 180, 0 });

  world.run(25);

  EXPECT_GT(glm::length(glm::vec2(ball.speed().x, ball.speed().z)), 3.0f);
  EXPECT_LT(glm::length(ball.speed()), 20.0f);
  const auto local = glm::inverse(paddle.orientation()) * (ball.position() - paddle.position());
  EXPECT_TRUE(std::fabs(local.z) > 0.65f || std::fabs(local.x) > 3.4f);
}

TEST(RigidBodyKinematic, AgainstStaticGeometryItRaisesNoEvents)
{
  World world;
  platformIn(world, { 1, 1, 1 }, { 0, 0.5f, 0 });

  world.step();

  EXPECT_TRUE(world.collisions.getCollisionEnters().empty());

  cube(world, "Box", { 1.4f, 0.5f, 0 });
  world.step();

  EXPECT_FALSE(world.collisions.getCollisionEnters().empty());
}

TEST(RigidBodyKinematic, ConstantMotionMovesAKinematicBodyAndStillIgnoresADynamicOne)
{
  World world(false);
  const auto platform = platformIn(world);
  const auto motion = std::make_shared<ConstantMotion>();
  motion->setVelocity({ 2, 0, 0 });
  platform.object->addComponent(motion);
  const auto box = cube(world, "Box", { 0, 1, 0 });
  EXPECT_FALSE(constantMotion::ignoredByRigidBody(*platform.object));
  EXPECT_TRUE(constantMotion::ignoredByRigidBody(*box.object));

  ConstantMotionRunner runner;
  for (uint64_t i = 1; i <= 150; ++i)
  {
    runner.step(*world.scene.objectManager, i, tick);
    world.step();
  }

  EXPECT_GT(platform.position().x, 5.0f);
  EXPECT_NEAR(box.speed().x, 2.0f, 0.05f);
  EXPECT_NEAR(box.position().x, platform.position().x, 0.2f);
}

TEST(RigidBodyKinematic, JsonCarriesItAndAnAbsentKeyKeepsIt)
{
  RigidBody source;
  source.setKinematic(true);
  EXPECT_EQ(source.serialize().at("kinematic"), nlohmann::json(true));

  RigidBody loaded;
  auto data = source.serialize();
  data.erase("kinematic");
  loaded.loadFromJSON(data);
  EXPECT_FALSE(loaded.isKinematic());
  loaded.loadFromJSON(source.serialize());
  EXPECT_TRUE(loaded.isKinematic());
  loaded.loadFromJSON(data);
  EXPECT_TRUE(loaded.isKinematic());
}

TEST(RigidBodyKinematic, ScriptsReadAndWriteItAndOnlyAChangeIsReplicated)
{
  World world(false);
  const auto part = cube(world, "Scripted", { 1, 2, 3 });
  part.body->setCenterOfMass({ 1, 0, 0 });
  const auto uuid = uuids::to_string(part.object->getUUID());

  BindingContext::setObjectManager(world.scene.objectManager.get());
  static_cast<void>(BindingContext::takeComponentEdits());
  const auto bindings = RigidBodyBindingsProvider::getBindings();

  bindings.setKinematic(uuid.c_str(), false);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
  bindings.setKinematic(uuid.c_str(), true);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  EXPECT_TRUE(bindings.getKinematic(uuid.c_str()));

  glm::vec3 center(0);
  bindings.getWorldCenterOfMass(uuid.c_str(), &center.x, &center.y, &center.z);
  expectNear(center, { 1, 2, 3 });

  BindingContext::setObjectManager(nullptr);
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

TEST(RigidBodyKinematic, UnderADynamicBodyItIsCarriedAlongAndMovesByItsOwnVelocityToo)
{
  World world(false);
  const auto root = cube(world, "Root", { 0, 0, 0 });
  root.body->setDoGravity(false);
  root.body->setLinearDamping(0.0f);
  drive(root, { 1, 0, 0 });
  // The root halves what is under it.
  const auto child = world.box("Child", { 0, 6, 0 }, { 4, 0.5f, 4 }, 1.0f, root.object);
  child.body->setKinematic(true);
  drive(child, { 0, 0, 1 });
  const auto rider = cube(world, "Rider", { 0, 4, 0 });

  world.run(2 * ticksPerSecond);

  EXPECT_NEAR(child.position().x, root.position().x, 0.05f);
  EXPECT_NEAR(child.position().z, 2.0f, 0.1f);
  EXPECT_NEAR(rider.position().x, child.position().x, 0.3f);
  EXPECT_NEAR(rider.position().y, child.position().y + 0.75f, 0.02f);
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

TEST(RigidBodyKinematic, AMoveForgottenCarriesNothing)
{
  for (const bool forgotten : { true, false })
  {
    World world;
    const auto platform = platformIn(world, { 4, 0.5f, 4 }, { 0, 0.5f, 0 });
    const auto box = cube(world, "Box", { 0, 1.5f, 0 });
    world.run(20);

    transformOf(platform.object)->setPosition({ 0.5f, 0.5f, 0 });
    if (forgotten)
    {
      kinematicMotion::forgetWrites(*world.scene.objectManager);
    }
    world.step();

    EXPECT_EQ(std::fabs(box.speed().x) < 0.01f, forgotten) << box.speed().x;
  }
}

TEST(RigidBodyKinematic, ASpinTooLargeToNameATurnLeavesWhatTouchesItFinite)
{
  World world;
  const auto platform = platformIn(world, { 4, 0.5f, 4 }, { 0, 0.5f, 0 });
  const auto box = cube(world, "Box", { 2, 1.5f, 0 });
  world.run(20);

  platform.body->setAngularVelocity({ 0, 1e20f, 0 });
  world.run(20);

  EXPECT_NEAR(box.position().x, 2.0f, 0.1f);
  EXPECT_NEAR(box.position().y, 1.5f, 0.1f);
  EXPECT_FALSE(glm::any(glm::isnan(box.speed())));
}

TEST(RigidBodyKinematic, NestedUnderADynamicBodyItsContactsShareThatBodysIsland)
{
  for (const bool dynamicRoot : { true, false })
  {
    World world(false);
    // A kinematic root, a dynamic child and a kinematic grandchild, or a dynamic root and a kinematic grandchild.
    const auto root = world.box("Root", { 0, 0, 0 }, glm::vec3(1), 2.0f);
    root.body->setKinematic(!dynamicRoot);
    const auto child = world.box("Child", { 5, 0, 0 }, glm::vec3(1), 2.0f, root.object);
    child.body->setKinematic(dynamicRoot);
    const auto grandchild = world.box("Grandchild", { 5, 0, 0 }, glm::vec3(1), 2.0f, child.object);
    grandchild.body->setKinematic(true);
    const auto& dynamic = dynamicRoot ? root : child;
    const auto onDynamic = cube(world, "OnDynamic", { dynamicRoot ? 0.0f : 5.0f, 1.45f, 0 });
    const auto onGrandchild = cube(world, "OnGrandchild", { 10, 1.45f, 0 });

    std::vector<std::vector<const Collider*>> islands;
    world.collisions.observeIslands([&islands](const auto& reported) { islands = reported; });
    world.step();

    ASSERT_EQ(islands.size(), 1u) << dynamicRoot;
    for (const auto* part : { &dynamic, &onDynamic, &grandchild, &onGrandchild })
    {
      const auto collider = part->object->getComponent<Collider>(ComponentType::collider);
      EXPECT_NE(std::ranges::find(islands.front(), collider.get()), islands.front().end()) << dynamicRoot;
    }
  }
}

TEST(RigidBodyKinematic, AMoveForgottenUnderAChildWithoutABodyCarriesNothing)
{
  World world;
  const auto platform = platformIn(world, { 1, 0.5f, 1 }, { 0, 0.5f, 0 });
  const auto child = fixtures::addChildObject(world.scene, "Child", platform.object);
  transformOf(child)->setPosition({ 3, 0, 0 });
  const auto box = cube(world, "Box", { 0, 1.5f, 0 });
  world.run(20);

  kinematicMotion::forgetWrites(*world.scene.objectManager);
  world.step();

  EXPECT_LT(glm::length(box.speed()), 0.05f);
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
