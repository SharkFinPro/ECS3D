#include <gtest/gtest.h>

#include "HingeJointFixtures.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <uuid.h>

namespace {
  using fixtures::addObject;
  using fixtures::transformOf;
  using namespace hingeFixtures;
}

TEST(HingeJointSolver, ACartInFreeFallHoldsTogetherWithNoContactsAtAll)
{
  World world(false);
  auto cart = makeCart(world, { 0, 20, 0 });

  // Turning about the axle direction, the parts only stay together if the joints hold them, and the joints pull
  // each wheel toward the chassis in a direction that sweeps through up: unjointed, they would just fall alike.
  const auto spin = glm::vec3(0, 0, glm::radians(90.0f));
  for (const auto& part : { cart.chassis, cart.wheels[0], cart.wheels[1], cart.wheels[2], cart.wheels[3] })
  {
    part.body->setVelocity(glm::cross(spin, part.position() - cart.chassis.position()) * tick);
    part.body->setAngularVelocity({ 0, 0, 90 });
  }

  // Stopped before the turning parts come round to touch each other.
  float worst = 0.0f;
  bool everySupported = false;
  for (int i = 0; i < 45; ++i)
  {
    world.step();
    worst = std::max(worst, cart.maxGapNow());
    everySupported = everySupported || !cart.chassis.body->isFalling() ||
      std::ranges::any_of(cart.wheels, [](const Part& wheel) { return !wheel.body->isFalling(); });
  }

  // Holding together is not holding up: nothing carries the cart, so it never counts as resting.
  EXPECT_FALSE(everySupported);
  EXPECT_LT(worst, maxGap);
  EXPECT_LT(cart.chassis.position().y, 20.0f - 2.0f);
}

TEST(HingeJointSolver, ACartSetDownOnAFloorStandsStillAndFallsAsleep)
{
  World world;
  const auto cart = makeCart(world, { 0, 0.8f, 0 });

  float worstGap = 0.0f;
  float drift = 0.0f;
  float horizontal = 0.0f;
  int asleepAt = -1;
  for (int i = 0; i < 10 * ticksPerSecond; ++i)
  {
    world.step();
    worstGap = std::max(worstGap, cart.maxGapNow());
    drift = std::max(drift, std::abs(cart.chassis.position().y - 0.8f));
    horizontal = std::max(horizontal, glm::length(glm::vec2(cart.chassis.position().x, cart.chassis.position().z)));
    if (asleepAt < 0 && cart.allAsleep())
    {
      asleepAt = i;
    }
  }

  float wheelOff = 0.0f;
  for (const auto& wheel : cart.wheels)
  {
    wheelOff = std::max(wheelOff, std::abs(wheel.position().y - wheelRadius));
  }

  EXPECT_LT(drift, 0.005f);
  EXPECT_LT(horizontal, 0.01f);
  EXPECT_LT(worstGap, maxGap);
  EXPECT_LT(wheelOff, 0.01f);
  ASSERT_GE(asleepAt, 0);
  EXPECT_LT(asleepAt, 5 * ticksPerSecond);
  EXPECT_TRUE(cart.allAsleep());
}

TEST(HingeJointSolver, ACartGivenAPushRollsOnItsWheelsWithoutSlipping)
{
  World world;
  auto cart = makeCart(world, { 0, 0.8f, 0 });
  launch(cart, { 2, 0, 0 });

  float worstGap = 0.0f;
  float worstTilt = 0.0f;
  for (int i = 0; i < ticksPerSecond; ++i)
  {
    world.step();
    worstGap = std::max(worstGap, cart.maxGapNow());
    worstTilt = std::max(worstTilt, cart.tiltDegrees());
  }

  EXPECT_GT(cart.chassis.position().x, 5.0f);
  EXPECT_LT(worstGap, maxGap);
  EXPECT_LT(worstTilt, 2.0f);

  for (size_t i = 0; i < cart.wheels.size(); ++i)
  {
    const float rolling = std::abs(cart.spinOf(i)) * wheelRadius;
    const float travelling = cart.travelOf(i);
    EXPECT_NEAR(rolling, travelling, travelling * 0.1f);
  }
}

TEST(HingeJointSolver, ATurningCartSpinsItsWheelsAtDifferentRatesAndStillRolls)
{
  World world;
  auto cart = makeCart(world, { 0, 0.8f, 0 });
  launch(cart, { 2, 0, 0 }, 60.0f, true);

  // The widest left/right difference over the window is what counts, so the few ticks the sideways grip takes to stop
  // the turn only have to include one where the sides differ. The rolling check averages over the whole window.
  float widest = 0.0f;
  float worstGap = 0.0f;
  float rolling = 0.0f;
  float travelling = 0.0f;
  constexpr int window = 25;
  for (int i = 0; i < window; ++i)
  {
    world.step();
    worstGap = std::max(worstGap, cart.maxGapNow());

    const float left = (std::abs(cart.spinOf(0)) + std::abs(cart.spinOf(1))) * 0.5f;
    const float right = (std::abs(cart.spinOf(2)) + std::abs(cart.spinOf(3))) * 0.5f;
    widest = std::max(widest, std::abs(left - right) / ((left + right) * 0.5f));
    for (size_t w = 0; w < cart.wheels.size(); ++w)
    {
      rolling += std::abs(cart.spinOf(w)) * wheelRadius / (4.0f * window);
      travelling += cart.travelOf(w) / (4.0f * window);
    }
  }

  EXPECT_GT(widest, 0.1f);
  EXPECT_NEAR(rolling, travelling, travelling * 0.1f);
  EXPECT_LT(worstGap, maxGap);
}

TEST(HingeJointSolver, AWheelKeepsItsOwnSpinWhileTheOthersStayStill)
{
  World world(false);
  auto cart = makeCart(world, { 0, 20, 0 });
  cart.wheels[0].body->setAngularVelocity({ 0, 0, 360 });

  world.run(ticksPerSecond);

  const float spun = std::abs(cart.spinOf(0));
  EXPECT_GT(spun, 3.0f);
  for (size_t i = 1; i < cart.wheels.size(); ++i)
  {
    EXPECT_LT(std::abs(cart.spinOf(i)), spun * 0.05f);
  }
}

TEST(HingeJointSolver, ACartOnAnInclineSteepEnoughToRollItRollsDownhillAndStaysAwake)
{
  World world;
  // Rolling resistance holds a wheel on anything gentler than about three degrees, a lone sphere as well.
  transformOf(world.floor)->setRotation({ 0, 0, 5.0f });
  const auto cart = makeCart(world, { 0, 0.8f, 0 });

  bool everAsleep = false;
  for (int i = 0; i < 5 * ticksPerSecond; ++i)
  {
    world.step();
    everAsleep = everAsleep || cart.chassis.body->isAsleep();
  }

  EXPECT_FALSE(everAsleep);
  EXPECT_LT(cart.chassis.position().x, -1.0f);
  EXPECT_LT(cart.maxGapNow(), maxGap);
}

TEST(HingeJointSolver, ACartOnFlatGroundWithAResidualSpeedComesToRestAndSleeps)
{
  World world;
  auto cart = makeCart(world, { 0, 0.8f, 0 });
  launch(cart, { 0.05f, 0, 0 });

  world.run(10 * ticksPerSecond);

  EXPECT_TRUE(cart.allAsleep());
  EXPECT_LT(cart.maxGapNow(), maxGap);
}

TEST(HingeJointSolver, ACartWithAHeavyChassisStandsAsWellAsALightOne)
{
  World world;
  const auto cart = makeCart(world, { 0, 0.8f, 0 }, 40.0f, 1.0f);

  float worstGap = 0.0f;
  float drift = 0.0f;
  float horizontal = 0.0f;
  for (int i = 0; i < 10 * ticksPerSecond; ++i)
  {
    world.step();
    worstGap = std::max(worstGap, cart.maxGapNow());
    drift = std::max(drift, std::abs(cart.chassis.position().y - 0.8f));
    horizontal = std::max(horizontal, glm::length(glm::vec2(cart.chassis.position().x, cart.chassis.position().z)));
  }

  float wheelOff = 0.0f;
  for (const auto& wheel : cart.wheels)
  {
    wheelOff = std::max(wheelOff, std::abs(wheel.position().y - wheelRadius));
  }

  EXPECT_LT(drift, 0.005f);
  EXPECT_LT(horizontal, 0.01f);
  EXPECT_LT(worstGap, maxGap);
  EXPECT_LT(wheelOff, 0.01f);
  EXPECT_TRUE(cart.allAsleep());
}

TEST(HingeJointSolver, ASleepingCartWakesWhenAForceIsQueuedOnItsChassisAndRolls)
{
  World world;
  const auto cart = makeCart(world, { 0, 0.8f, 0 });
  world.run(5 * ticksPerSecond);
  ASSERT_TRUE(cart.allAsleep());
  const float startX = cart.chassis.position().x;

  cart.chassis.body->addPendingForce({ 2, 0, 0 }, cart.chassis.position(), ForceMode::velocityChange);
  world.run(ticksPerSecond);

  float rolling = 0.0f;
  for (size_t i = 0; i < cart.wheels.size(); ++i)
  {
    rolling = std::max(rolling, std::abs(cart.spinOf(i)));
  }

  EXPECT_FALSE(cart.chassis.body->isAsleep());
  EXPECT_GT(cart.chassis.position().x - startX, 1.0f);
  EXPECT_GT(rolling, 1.0f);
  EXPECT_LT(cart.maxGapNow(), maxGap);
}

