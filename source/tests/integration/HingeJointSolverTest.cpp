#include <gtest/gtest.h>

#include "HingeJointFixtures.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <utility>
#include <uuid.h>

namespace {
  using fixtures::addObject;
  using fixtures::transformOf;
  using namespace hingeFixtures;
}

TEST(HingeJointSolver, APendulumHingedToTheWorldSwingsAndKeepsItsAnchorAndAxis)
{
  World world(false);
  const glm::vec3 pivot(0, 10, 0);
  const auto beam = world.box("Beam", pivot + glm::vec3(2, 0, 0), { 2.0f, 0.2f, 0.2f }, 10.0f);
  hinge(beam, uuids::uuid{}, { -1, 0, 0 }, { 0, 0, 1 });

  float worstGap = 0.0f;
  float worstAxis = 0.0f;
  float lowest = pivot.y;
  for (int i = 0; i < 5 * ticksPerSecond; ++i)
  {
    world.step();

    const auto anchor = beam.position() + beam.orientation() * glm::vec3(-2, 0, 0);
    worstGap = std::max(worstGap, glm::length(anchor - pivot));
    const auto axis = beam.orientation() * glm::vec3(0, 0, 1);
    worstAxis = std::max(worstAxis, glm::degrees(std::acos(std::clamp(axis.z, -1.0f, 1.0f))));
    lowest = std::min(lowest, beam.position().y);
  }

  EXPECT_LT(worstGap, maxGap);
  EXPECT_LT(worstAxis, 1.0f);
  EXPECT_LT(lowest, pivot.y - 1.0f);
}

TEST(HingeJointSolver, ABodyHingedAboutZKeepsItsSpinAboutZAndLosesItAboutX)
{
  World world(false);
  const auto body = world.box("Body", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  body.body->setDoGravity(false);
  hinge(body, uuids::uuid{}, glm::vec3(0), { 0, 0, 1 });
  body.body->setAngularVelocity({ 60, 0, 90 });

  world.step();

  // The hinge is bound where the first tick's turn left the body, so its axis is the body's own z.
  const auto spin = body.body->getAngularVelocity();
  const auto axis = body.orientation() * glm::vec3(0, 0, 1);
  const float along = glm::dot(spin, axis);
  const float across = glm::length(spin - axis * along);
  EXPECT_NEAR(along, 90.0f * std::exp(-body.body->getAngularDamping() * PhysicsSystem::referenceStep), 0.5f);
  EXPECT_LT(across, 0.5f);
}

TEST(HingeJointSolver, TheBearingBrakesTheSpinAboutTheAxis)
{
  World world(false);
  const auto free = world.wheel("Free", { -3, 10, 0 }, 1.0f);
  const auto damped = world.wheel("Damped", { 3, 10, 0 }, 1.0f);
  free.body->setDoGravity(false);
  damped.body->setDoGravity(false);
  hinge(free, uuids::uuid{}, glm::vec3(0), { 0, 0, 1 });
  hinge(damped, uuids::uuid{}, glm::vec3(0), { 0, 0, 1 })->setBearingDamping(2.0f);
  free.body->setAngularVelocity({ 0, 0, 360 });
  damped.body->setAngularVelocity({ 0, 0, 360 });

  world.run(ticksPerSecond);

  const float freeSpin = free.body->getAngularVelocity().z;
  const float dampedSpin = damped.body->getAngularVelocity().z;
  const float engine = std::exp(-free.body->getAngularDamping() * 50.0f * PhysicsSystem::referenceStep);
  const float expected = std::pow(1.0f - 2.0f * tick, 50.0f);
  EXPECT_NEAR(freeSpin, 360.0f * engine, 360.0f * engine * 0.01f);
  EXPECT_NEAR(dampedSpin / freeSpin, expected, expected * 0.05f);
}

TEST(HingeJointSolver, AWheelOverlappingItsChassisCollidesWithItOnlyWhenTheJointSaysSo)
{
  const auto overlap = [](const bool collideConnected)
  {
    World world(false);
    const auto chassis = world.box("Chassis", { 0, 10, 0 }, { 1.5f, 0.3f, 0.8f }, 10.0f);
    const auto wheel = world.wheel("Wheel", { 1.0f, 10, 0.9f }, 1.0f);
    chassis.body->setDoGravity(false);
    wheel.body->setDoGravity(false);
    hinge(wheel, chassis.object->getUUID(), glm::vec3(0), { 0, 0, 1 })->setCollideConnected(collideConnected);

    bool met = false;
    bool solved = false;
    for (int i = 0; i < 10; ++i)
    {
      world.step();
      const auto pair = CollisionPair::make(chassis.object->getUUID(), wheel.object->getUUID());
      met = met || std::ranges::find(world.collisions.getCollisionEnters(), pair) !=
        world.collisions.getCollisionEnters().end();
      solved = solved || !world.collisions.getContactCache().empty();
    }

    return std::pair{ met, solved };
  };

  const auto [metWithout, solvedWithout] = overlap(false);
  const auto [metWith, solvedWith] = overlap(true);
  EXPECT_TRUE(metWith);
  EXPECT_TRUE(solvedWith);
  EXPECT_FALSE(metWithout);
  EXPECT_FALSE(solvedWithout);
}

TEST(HingeJointSolver, AJointToNowhereOrToItsOwnBodyLeavesTheBodyFalling)
{
  World world(false);
  const auto control = world.box("Control", { -4, 10, 0 }, glm::vec3(1), 10.0f);
  const auto missing = world.box("Missing", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  const auto own = world.box("Own", { 4, 10, 0 }, glm::vec3(1), 10.0f);
  hinge(missing, uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value(), glm::vec3(0), { 0, 0, 1 });
  hinge(own, own.object->getUUID(), glm::vec3(0), { 0, 0, 1 });

  EXPECT_NO_THROW(world.run(ticksPerSecond));

  const float fell = 10.0f - control.position().y;
  EXPECT_GT(fell, 5.0f);
  EXPECT_NEAR(missing.position().y, control.position().y, 1e-4f);
  EXPECT_NEAR(own.position().y, control.position().y, 1e-4f);
}

TEST(HingeJointSolver, AJointBindsAtTheTickItIsFirstSolvedAfterAReset)
{
  const auto run = [](const bool reset)
  {
    World world(false);
    const auto wheel = world.wheel("Wheel", { 0, 10, 0 }, 1.0f);
    wheel.body->setDoGravity(false);
    hinge(wheel, uuids::uuid{}, glm::vec3(0), { 0, 0, 1 });
    world.run(5);

    if (reset)
    {
      world.collisions.reset();
    }

    transformOf(wheel.object)->setPosition({ 6, 10, 0 });
    world.run(10);

    return wheel.position();
  };

  const auto held = run(false);
  const auto rebound = run(true);
  EXPECT_LT(held.x, 1.0f);
  EXPECT_NEAR(rebound.x, 6.0f, 0.05f);
  EXPECT_NEAR(rebound.y, 10.0f, 0.05f);
}

TEST(HingeJointSolver, ABodyHingedToStaticGeometryHangsFromItAndSwings)
{
  World world(false);
  const auto anchorBlock = addObject(world.scene, "Block", { 0, 10, 0 }, { 0.5f, 0.5f, 0.5f });
  fixtures::addBoxCollider(anchorBlock);
  const auto beam = world.box("Beam", { 2, 10, 0 }, { 2.0f, 0.2f, 0.2f }, 10.0f);
  hinge(beam, anchorBlock->getUUID(), { -1, 0, 0 }, { 0, 0, 1 });

  float worstGap = 0.0f;
  float lowest = 10.0f;
  for (int i = 0; i < 3 * ticksPerSecond; ++i)
  {
    world.step();
    const auto anchor = beam.position() + beam.orientation() * glm::vec3(-2, 0, 0);
    worstGap = std::max(worstGap, glm::length(anchor - glm::vec3(0, 10, 0)));
    lowest = std::min(lowest, beam.position().y);
  }

  EXPECT_LT(worstGap, maxGap);
  EXPECT_LT(lowest, 10.0f - 1.0f);
  EXPECT_GT(lowest, 10.0f - 2.5f);
}

TEST(HingeJointSolver, AHingeToASleepingBodyWakesItWithItsGroup)
{
  World world;
  const auto sleeper = world.box("Sleeper", { 0, 1, 0 }, glm::vec3(1), 10.0f);
  world.run(3 * ticksPerSecond);
  ASSERT_TRUE(sleeper.body->isAsleep());

  const auto swinger = world.box("Swinger", { 0, 6, 0 }, glm::vec3(1), 10.0f);
  hinge(swinger, sleeper.object->getUUID(), { 0, 0, 0 }, { 0, 0, 1 });
  world.step();

  EXPECT_FALSE(sleeper.body->isAsleep());
  EXPECT_FALSE(swinger.body->isAsleep());
}

TEST(HingeJointSolver, AnAxisKnockedOutOfLineIsTurnedBackByThePushesNotTheVelocity)
{
  World world(false);
  const auto body = world.box("Body", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  body.body->setDoGravity(false);
  hinge(body, uuids::uuid{}, glm::vec3(0), { 0, 0, 1 });
  world.run(3);

  transformOf(body.object)->setRotation({ 10, 0, 0 });
  const auto angleNow = [&body]
  {
    const auto axis = body.orientation() * glm::vec3(0, 0, 1);

    return glm::degrees(std::acos(std::clamp(axis.z, -1.0f, 1.0f)));
  };
  const float knocked = angleNow();

  world.step();
  const float afterOne = angleNow();
  const float spin = glm::length(body.body->getAngularVelocity());
  world.run(9);

  EXPECT_NEAR(knocked, 10.0f, 0.01f);
  EXPECT_LT(afterOne, knocked * 0.5f);
  EXPECT_LT(angleNow(), 0.1f);
  EXPECT_LT(spin, 0.1f);
}

TEST(HingeJointSolver, TwoBodiesWithNoColliderAreHeldTogetherAsWell)
{
  World world(false);
  const auto first = addObject(world.scene, "First", { 0, 10, 0 });
  const auto second = addObject(world.scene, "Second", { 3, 10, 0 });
  const Part a{ first, fixtures::addRigidBody(first) };
  const Part b{ second, fixtures::addRigidBody(second) };
  hinge(b, a.object->getUUID(), { -3, 0, 0 }, { 0, 0, 1 });
  a.body->setDoGravity(false);

  float worst = 0.0f;
  for (int i = 0; i < 2 * ticksPerSecond; ++i)
  {
    world.step();
    const auto anchor = b.position() + b.orientation() * glm::vec3(-3, 0, 0);
    worst = std::max(worst, glm::length(anchor - a.position()));
  }

  EXPECT_LT(worst, maxGap);
  EXPECT_LT(a.position().y, 10.0f - 1.0f);
}

TEST(HingeJointSolver, ABodyHingedToStaticGeometryFollowsItWhenItMoves)
{
  const auto follows = [](const bool collider)
  {
    World world(false);
    const auto pivot = addObject(world.scene, "Pivot", { 0, 10, 0 }, { 0.5f, 0.5f, 0.5f });
    if (collider)
    {
      fixtures::addBoxCollider(pivot);
    }

    const auto beam = world.box("Beam", { 2, 10, 0 }, { 2.0f, 0.2f, 0.2f }, 10.0f);
    beam.body->setDoGravity(false);
    hinge(beam, pivot->getUUID(), { -1, 0, 0 }, { 0, 0, 1 });
    world.run(10);

    transformOf(pivot)->setPosition({ 6, 10, 0 });
    world.run(2 * ticksPerSecond);

    const auto anchor = beam.position() + beam.orientation() * glm::vec3(-2, 0, 0);

    return glm::length(anchor - glm::vec3(6, 10, 0));
  };

  EXPECT_LT(follows(true), 0.05f);
  EXPECT_LT(follows(false), 0.05f);
}

TEST(HingeJointSolver, AHangingBodyAsleepOnAMovingStaticPivotWakesAndFollows)
{
  World world(false);
  const auto pivot = addObject(world.scene, "Pivot", { 0, 10, 0 });
  const auto beam = world.box("Beam", { 0, 8, 0 }, { 0.2f, 2.0f, 0.2f }, 10.0f);
  hinge(beam, pivot->getUUID(), { 0, 1, 0 }, { 0, 0, 1 });
  world.run(5 * ticksPerSecond);
  ASSERT_TRUE(beam.body->isAsleep());

  transformOf(pivot)->setPosition({ 4, 10, 0 });
  world.step();
  EXPECT_FALSE(beam.body->isAsleep());

  world.run(3 * ticksPerSecond);
  const auto anchor = beam.position() + beam.orientation() * glm::vec3(0, 2, 0);
  EXPECT_LT(glm::length(anchor - glm::vec3(4, 10, 0)), 0.05f);
}

TEST(HingeJointSolver, APivotNestedUnderAMovingBodyCarriesItsHingedBodyAlong)
{
  World world(false);
  const auto carrier = world.box("Carrier", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  carrier.body->setDoGravity(false);
  const auto pivot = fixtures::addChildObject(world.scene, "Pivot", carrier.object);
  transformOf(pivot)->setPosition({ 0, 0, 0 });
  const auto beam = world.box("Beam", { 0, 8, 0 }, { 0.2f, 2.0f, 0.2f }, 10.0f);
  hinge(beam, pivot->getUUID(), { 0, 1, 0 }, { 0, 0, 1 });
  carrier.body->setVelocity({ 0.05f, 0, 0 });

  float worstGap = 0.0f;
  for (int i = 0; i < 2 * ticksPerSecond; ++i)
  {
    world.step();
    const auto anchor = beam.position() + beam.orientation() * glm::vec3(0, 2, 0);
    const float gap = glm::length(anchor - transformOf(pivot)->getPosition());
    worstGap = std::max(worstGap, gap);
  }

  EXPECT_GT(carrier.position().x, 1.0f);
  EXPECT_GT(beam.position().x, 1.0f);
  EXPECT_LT(worstGap, 0.1f);
}

TEST(HingeJointSolver, AJointOwnedUnderAMovingBodyCarriesItsHingedBodyAlong)
{
  World world(false);
  const auto carrier = world.box("Carrier", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  carrier.body->setDoGravity(false);
  const auto owner = fixtures::addChildObject(world.scene, "Owner", carrier.object);
  transformOf(owner)->setPosition({ 0, 0, 0 });
  const auto beam = world.box("Beam", { 0, 8, 0 }, { 0.2f, 2.0f, 0.2f }, 10.0f);
  hinge({ owner, nullptr }, beam.object->getUUID(), { 0, 0, 0 }, { 0, 0, 1 });
  carrier.body->setVelocity({ 0.05f, 0, 0 });

  float worstGap = 0.0f;
  for (int i = 0; i < 2 * ticksPerSecond; ++i)
  {
    world.step();
    const auto anchor = beam.position() + beam.orientation() * glm::vec3(0, 2, 0);
    const float gap = glm::length(anchor - transformOf(owner)->getPosition());
    worstGap = std::max(worstGap, gap);
  }

  EXPECT_GT(carrier.position().x, 1.0f);
  EXPECT_GT(beam.position().x, 1.0f);
  EXPECT_LT(worstGap, 0.1f);
}

TEST(HingeJointSolver, ManyJointedPairsAllBindAndHold)
{
  World world(false);
  constexpr int pairs = 20;
  std::vector<std::pair<Part, Part>> bodies;
  for (int i = 0; i < pairs; ++i)
  {
    const float x = static_cast<float>(i) * 6.0f;
    const auto anchored = world.box("Anchored" + std::to_string(i), { x, 10, 0 }, glm::vec3(0.5f), 10.0f);
    anchored.body->setDoGravity(false);
    const auto swinging = world.box("Swinging" + std::to_string(i), { x + 1.5f, 10, 0 }, { 1.5f, 0.2f, 0.2f }, 10.0f);
    hinge(swinging, anchored.object->getUUID(), { -1, 0, 0 }, { 0, 0, 1 });
    bodies.emplace_back(anchored, swinging);
  }

  // A joint to nowhere among the many is inert, and what it did not bind is still not held.
  const auto stray = world.box("Stray", { -6, 10, 0 }, glm::vec3(1), 10.0f);
  hinge(stray, uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value(), glm::vec3(0), { 0, 0, 1 });

  float worstGap = 0.0f;
  float lowest = 10.0f;
  for (int i = 0; i < 2 * ticksPerSecond; ++i)
  {
    world.step();
    for (const auto& [anchored, swinging] : bodies)
    {
      const auto anchor = swinging.position() + swinging.orientation() * glm::vec3(-1.5f, 0, 0);
      worstGap = std::max(worstGap, glm::length(anchor - anchored.position()));
      lowest = std::min(lowest, swinging.position().y);
    }
  }

  EXPECT_LT(worstGap, maxGap);
  EXPECT_LT(lowest, 10.0f - 0.5f);
  EXPECT_LT(stray.position().y, 10.0f - 5.0f);
}
