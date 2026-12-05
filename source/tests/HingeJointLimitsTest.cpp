#include <gtest/gtest.h>

#include "HingeJointFixtures.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::transformOf;
  using namespace hingeFixtures;

  // Degrees of tolerance on a limit: the speculative bound stops the body within a tick's turn of it.
  constexpr float limitSlack = 2.0f;

  // The turn of the part about the world z axis, from its x axis.
  float angleZ(const Part& part)
  {
    const auto x = part.orientation() * glm::vec3(1, 0, 0);

    return glm::degrees(std::atan2(x.y, x.x));
  }

  struct Spinner {
    World world{ false };
    Part part;
    std::shared_ptr<HingeJoint> joint;

    // A weightless box hinged to the world about z at its center, bound on the first tick and then set spinning.
    explicit Spinner(const float degreesPerSecond)
    {
      part = world.box("Spinner", { 0, 10, 0 }, glm::vec3(1), 10.0f);
      part.body->setDoGravity(false);
      joint = hinge(part, uuids::uuid{}, glm::vec3(0), { 0, 0, 1 });
      world.step();
      part.body->setAngularVelocity({ 0, 0, degreesPerSecond });
    }

    void limit(const float lower, const float upper)
    {
      joint->setLimitsEnabled(true);
      joint->setLowerLimit(lower);
      joint->setUpperLimit(upper);
    }

    std::vector<float> angles(const int ticks)
    {
      std::vector<float> turned;
      for (int i = 0; i < ticks; ++i)
      {
        world.step();
        turned.push_back(angleZ(part));
      }

      return turned;
    }
  };

  struct Pendulum {
    World world{ false };
    Part beam;
    std::shared_ptr<HingeJoint> joint;

    // The beam hangs from a pivot at its left end and starts horizontal, so swinging down is a negative turn.
    Pendulum()
    {
      beam = world.box("Beam", { 2, 10, 0 }, { 2.0f, 0.2f, 0.2f }, 10.0f);
      joint = hinge(beam, uuids::uuid{}, { -1, 0, 0 }, { 0, 0, 1 });
    }
  };
}

TEST(HingeJointLimits, AnUnlimitedHingeSpinsPastNinetyDegreesAndALimitedOneStopsAtItsLimit)
{
  Spinner free(180.0f);
  const auto freeAngles = free.angles(40);
  EXPECT_GT(*std::ranges::max_element(freeAngles), 90.0f);

  Spinner limited(180.0f);
  limited.limit(-30.0f, 30.0f);
  const auto angles = limited.angles(40);

  EXPECT_LT(*std::ranges::max_element(angles), 30.0f + limitSlack);
  EXPECT_NEAR(angles.back(), 30.0f, limitSlack);

  for (const float angle : limited.angles(100))
  {
    EXPECT_NEAR(angle, 30.0f, limitSlack);
  }
}

TEST(HingeJointLimits, TheLowerLimitHoldsToo)
{
  Spinner limited(-180.0f);
  limited.limit(-30.0f, 30.0f);

  const auto angles = limited.angles(80);

  EXPECT_GT(*std::ranges::min_element(angles), -30.0f - limitSlack);
  EXPECT_NEAR(angles.back(), -30.0f, limitSlack);
}

TEST(HingeJointLimits, APendulumSwingingPastItsLimitStopsAtItAndRestsThere)
{
  Pendulum free;
  float lowestFree = 0.0f;
  for (int i = 0; i < 100; ++i)
  {
    free.world.step();
    lowestFree = std::min(lowestFree, angleZ(free.beam));
  }

  EXPECT_LT(lowestFree, -80.0f);

  Pendulum limited;
  limited.joint->setLimitsEnabled(true);
  limited.joint->setLowerLimit(-40.0f);
  limited.joint->setUpperLimit(20.0f);

  float lowest = 0.0f;
  for (int i = 0; i < 5 * ticksPerSecond; ++i)
  {
    limited.world.step();
    lowest = std::min(lowest, angleZ(limited.beam));
  }

  EXPECT_GT(lowest, -40.0f - limitSlack);
  EXPECT_NEAR(angleZ(limited.beam), -40.0f, limitSlack);
  EXPECT_LT(glm::length(limited.beam.body->getAngularVelocity()), 5.0f);
}

TEST(HingeJointLimits, ASwappedPairLimitsTheSameRangeAsAnOrderedOne)
{
  Spinner ordered(180.0f);
  ordered.limit(-30.0f, 30.0f);
  Spinner swapped(180.0f);
  swapped.limit(30.0f, -30.0f);

  const auto expected = ordered.angles(60);
  const auto actual = swapped.angles(60);

  EXPECT_NEAR(*std::ranges::max_element(expected), 30.0f, limitSlack);
  for (size_t i = 0; i < expected.size(); ++i)
  {
    EXPECT_NEAR(actual[i], expected[i], 1e-3f) << i;
  }
}

TEST(HingeJointLimits, EqualLimitsHoldTheBindAngleUnderASpin)
{
  Spinner locked(180.0f);
  locked.limit(0.0f, 0.0f);

  for (const float angle : locked.angles(100))
  {
    EXPECT_NEAR(angle, 0.0f, 1.0f);
  }

  Spinner slewed(-120.0f);
  slewed.limit(10.0f, 10.0f);
  EXPECT_NEAR(slewed.angles(100).back(), 10.0f, 1.0f);
}

TEST(HingeJointLimits, InsideTheRangeALimitedHingeMovesAsAnUnlimitedOneDoes)
{
  Pendulum free;
  Pendulum limited;
  limited.joint->setLimitsEnabled(true);
  limited.joint->setLowerLimit(-170.0f);
  limited.joint->setUpperLimit(170.0f);

  for (int i = 0; i < 100; ++i)
  {
    free.world.step();
    limited.world.step();

    EXPECT_NEAR(angleZ(limited.beam), angleZ(free.beam), 0.01f) << i;
  }

  EXPECT_LT(angleZ(free.beam), -20.0f);
}

TEST(HingeJointLimits, TwoBodiesHingedTogetherAreLimitedInTheirRelativeAngle)
{
  const auto relativeTurn = [](const bool limited)
  {
    World world(false);
    const auto first = world.box("First", { 0, 10, 0 }, glm::vec3(1), 10.0f);
    const auto second = world.box("Second", { 0, 10, 0 }, glm::vec3(1), 10.0f);
    first.body->setDoGravity(false);
    second.body->setDoGravity(false);
    const auto joint = hinge(first, second.object->getUUID(), glm::vec3(0), { 0, 0, 1 });
    world.step();
    if (limited)
    {
      joint->setLimitsEnabled(true);
      joint->setLowerLimit(-30.0f);
      joint->setUpperLimit(30.0f);
    }

    first.body->setAngularVelocity({ 0, 0, 240 });
    second.body->setAngularVelocity({ 0, 0, 60 });

    float widest = 0.0f;
    for (int i = 0; i < 60; ++i)
    {
      world.step();
      widest = std::max(widest, angleZ(first) - angleZ(second));
    }

    return std::pair{ widest, angleZ(second) };
  };

  const auto [freeWidest, freeSecond] = relativeTurn(false);
  const auto [widest, second] = relativeTurn(true);

  EXPECT_GT(freeWidest, 90.0f);
  EXPECT_LT(widest, 30.0f + limitSlack);
  EXPECT_GT(widest, 30.0f - limitSlack);
  EXPECT_GT(std::fabs(second), 5.0f);
}

TEST(HingeJointLimits, ABodyPushedPastItsLimitIsEasedBackWithoutGainingSpeed)
{
  Spinner pushed(0.0f);
  pushed.limit(-30.0f, 30.0f);
  transformOf(pushed.part.object)->setWorldRotation(glm::vec3(0, 0, 60));

  float fastest = 0.0f;
  float previous = angleZ(pushed.part);
  EXPECT_NEAR(previous, 60.0f, 0.1f);

  for (int i = 0; i < 40; ++i)
  {
    pushed.world.step();
    fastest = std::max(fastest, glm::length(pushed.part.body->getAngularVelocity()));

    const float angle = angleZ(pushed.part);
    EXPECT_LE(angle, previous + 1e-3f) << i;
    previous = angle;
  }

  EXPECT_LT(fastest, 1.0f);
  EXPECT_NEAR(previous, 30.0f, 1.0f);
}

TEST(HingeJointLimits, ChangingTheLimitsDoesNotMoveTheZeroAngle)
{
  Spinner spinner(0.0f);
  spinner.limit(-30.0f, 30.0f);
  transformOf(spinner.part.object)->setWorldRotation(glm::vec3(0, 0, 20));
  spinner.world.run(5);
  EXPECT_NEAR(angleZ(spinner.part), 20.0f, 0.5f);

  spinner.limit(-10.0f, 10.0f);
  spinner.world.run(60);

  EXPECT_NEAR(angleZ(spinner.part), 10.0f, 1.0f);
}

TEST(HingeJointLimits, ARangeEndingAtAHalfTurnHoldsThereWithoutJumpingThroughTheRange)
{
  Spinner limited(240.0f);
  limited.limit(0.0f, 180.0f);
  const auto angles = limited.angles(200);

  EXPECT_GT(std::fabs(angles[30]), 90.0f);
  for (size_t i = 100; i < angles.size(); ++i)
  {
    EXPECT_GT(std::fabs(angles[i]), 180.0f - limitSlack) << i;
  }
}

TEST(HingeJointLimits, ABodyJustPastAHalfTurnLimitIsPushedBackTheShortWay)
{
  Spinner pushed(0.0f);
  pushed.limit(90.0f, 180.0f);
  transformOf(pushed.part.object)->setWorldRotation(glm::vec3(0, 0, -179));

  for (const float angle : pushed.angles(40))
  {
    EXPECT_GT(std::fabs(angle), 150.0f);
  }
}

TEST(HingeJointLimits, ARotatedScaledOwnerIsLimitedAboutItsOwnAxis)
{
  World world(false);
  const auto part = world.box("Tilted", { 0, 10, 0 }, { 1.0f, 2.0f, 0.5f }, 10.0f);
  part.body->setDoGravity(false);
  transformOf(part.object)->setWorldRotation(glm::vec3(30, 40, 20));
  const auto joint = hinge(part, uuids::uuid{}, glm::vec3(0), { 0, 1, 0 });
  joint->setLimitsEnabled(true);
  joint->setLowerLimit(-30.0f);
  joint->setUpperLimit(30.0f);
  world.step();

  const auto bind = part.orientation();
  const auto axis = part.orientation() * glm::vec3(0, 1, 0);
  part.body->setAngularVelocity(axis * 180.0f);

  float widest = 0.0f;
  float turned = 0.0f;
  for (int i = 0; i < 80; ++i)
  {
    world.step();
    const auto relative = part.orientation() * glm::inverse(bind);
    turned = glm::degrees(2.0f * std::atan2(glm::dot(glm::vec3(relative.x, relative.y, relative.z), axis), relative.w));
    widest = std::max(widest, turned);
  }

  EXPECT_LT(widest, 30.0f + limitSlack);
  EXPECT_NEAR(turned, 30.0f, limitSlack);
}

TEST(HingeJointLimits, AHingeToAStaticFrameObjectIsLimitedFromItsBindPose)
{
  World world(false);
  const auto frame = addObject(world.scene, "Frame", { 0, 10, 0 }, glm::vec3(0.5f));
  fixtures::addBoxCollider(frame);
  transformOf(frame)->setWorldRotation(glm::vec3(0, 0, 25));
  const auto part = world.box("Spinner", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  part.body->setDoGravity(false);
  const auto joint = hinge(part, frame->getUUID(), glm::vec3(0), { 0, 0, 1 });
  joint->setLimitsEnabled(true);
  joint->setLowerLimit(-30.0f);
  joint->setUpperLimit(30.0f);
  world.step();
  part.body->setAngularVelocity({ 0, 0, 180 });

  float widest = 0.0f;
  for (int i = 0; i < 80; ++i)
  {
    world.step();
    widest = std::max(widest, angleZ(part));
  }

  EXPECT_LT(widest, 30.0f + limitSlack);
  EXPECT_NEAR(angleZ(part), 30.0f, limitSlack);
}
