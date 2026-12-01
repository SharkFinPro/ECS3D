#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>

namespace {
  using namespace physicsFixtures;
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::transformOf;

  constexpr float restSpeed = 1e-5f;

  enum class Shape {
    cylinder,
    capsule,
    box
  };

  struct Config {
    Shape shape = Shape::cylinder;
    glm::vec3 position{ 0, 1.5f, 0 };
    glm::vec3 rotation{ 90, 0, 0 };
    glm::vec3 velocity{ 0 };
    glm::vec3 spin{ 0 };
    float friction = -1.0f;
    float slab = 20.0f;
    float slopeDegrees = 0.0f;
  };

  // A body of radius 0.5 and length 2 on a slab whose top face is y = 1 at its center, tilted to descend toward +x
  // by slopeDegrees. The default rotation lays a cylinder or capsule along z, so it rolls toward +x.
  struct Roller {
    fixtures::Scene scene = makeScene();
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    CollisionSystem collisions;

    explicit Roller(const Config& config)
    {
      const auto ground = addObject(scene, "Ground", { 0, 0, 0 });
      transformOf(ground)->setScale({ config.slab, 1, config.slab });
      transformOf(ground)->setRotation({ 0, 0, -config.slopeDegrees });
      fixtures::addBoxCollider(ground);

      object = addObject(scene, "Roller", config.position);
      transformOf(object)->setRotation(config.rotation);
      if (config.shape == Shape::box)
      {
        transformOf(object)->setScale({ 0.5f, 1, 0.5f });
        fixtures::addBoxCollider(object);
      }
      else if (config.shape == Shape::capsule)
      {
        fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
      }
      else
      {
        fixtures::addCylinderCollider(object, 0.5f, 2.0f);
      }

      body = addBody(object, true);
      body->setVelocity(config.velocity);
      body->setAngularVelocity(config.spin);
      if (config.friction >= 0.0f)
      {
        body->setFriction(config.friction);
      }
    }

    void run(const int ticks)
    {
      for (int tick = 0; tick < ticks; ++tick)
      {
        PhysicsSystem::fixedUpdate(*scene.objectManager, dt);
        collisions.fixedUpdate(*scene.objectManager, dt);
      }
    }

    [[nodiscard]] float x() const
    {
      return transformOf(object)->getPosition().x;
    }

    [[nodiscard]] float speed() const
    {
      return glm::length(body->getVelocity());
    }

    [[nodiscard]] float spinSpeed() const
    {
      return glm::length(body->getAngularVelocity());
    }

    [[nodiscard]] glm::vec3 axis() const
    {
      return localUpOf(transformOf(object)->getRotation());
    }

    [[nodiscard]] bool isStill() const
    {
      return body->isAsleep() || speed() < 1e-3f;
    }
  };

  Config pushed(const Shape shape)
  {
    Config config;
    config.shape = shape;
    config.velocity = { 0.3f, 0, 0 };
    return config;
  }

  float degreesBetween(const glm::vec3& first, const glm::vec3& second)
  {
    return glm::degrees(std::acos(std::clamp(glm::dot(first, second), -1.0f, 1.0f)));
  }

  // The worst angle the axis made with the horizontal, and with where it started.
  struct AxisDrift {
    float tilt = 0.0f;
    float veer = 0.0f;
  };

  AxisDrift runWatchingAxis(Roller& roller, const int ticks)
  {
    const auto start = roller.axis();
    AxisDrift drift;
    for (int tick = 0; tick < ticks; ++tick)
    {
      roller.run(1);
      const auto axis = roller.axis();
      drift.tilt = std::max(drift.tilt, glm::degrees(std::asin(std::clamp(std::fabs(axis.y), 0.0f, 1.0f))));
      drift.veer = std::max(drift.veer, degreesBetween(axis, start));
    }
    return drift;
  }
}

TEST(CylinderRolling, ACylinderLyingAcrossItsPushStopsNearWhereACapsuleDoes)
{
  Roller capsule(pushed(Shape::capsule));
  Roller cylinder(pushed(Shape::cylinder));

  capsule.run(300);
  const auto drift = runWatchingAxis(cylinder, 300);

  EXPECT_GT(capsule.x(), 1.0f);
  EXPECT_NEAR(cylinder.x(), capsule.x(), 0.2f * capsule.x());
  EXPECT_LT(drift.tilt, 1.0f);
  EXPECT_LT(drift.veer, 1.0f);
}

TEST(CylinderRolling, WithoutFrictionTheSameCylinderRollsFarPastWhereItStops)
{
  auto config = pushed(Shape::cylinder);
  config.slab = 200.0f;
  Roller resisted(config);
  config.friction = 0.0f;
  Roller free(config);

  resisted.run(100);
  free.run(100);

  EXPECT_GT(resisted.x(), 1.0f);
  EXPECT_GT(free.x(), 3.0f * resisted.x());
}

TEST(CylinderRolling, ACylinderRollingAcrossItsAxisComesToExactRest)
{
  Roller cylinder(pushed(Shape::cylinder));

  cylinder.run(5);
  EXPECT_GT(cylinder.speed(), 1e-3f);

  cylinder.run(295);

  EXPECT_TRUE(cylinder.isStill());
  EXPECT_LT(cylinder.speed(), restSpeed);
  EXPECT_EQ(cylinder.spinSpeed(), 0.0f);
}

TEST(CylinderRolling, ALyingCylinderSpinningAboutTheNormalGrindsToExactRest)
{
  Config config;
  config.rotation = { 0, 0, 90 };
  config.spin = { 0, 100, 0 };
  Roller grinding(config);
  config.friction = 0.0f;
  Roller frictionless(config);

  grinding.run(30);
  frictionless.run(30);
  EXPECT_GT(frictionless.spinSpeed(), 1.0f);
  EXPECT_LT(grinding.spinSpeed(), frictionless.spinSpeed());

  grinding.run(270);
  frictionless.run(270);
  EXPECT_GT(frictionless.spinSpeed(), 0.0f);
  EXPECT_EQ(grinding.spinSpeed(), 0.0f);
}

TEST(CylinderRolling, ACylinderSlidingAlongItsAxisStopsWithoutRolling)
{
  Config config;
  config.rotation = { 0, 0, 90 };
  config.velocity = { 0.3f * std::sqrt(PhysicsSystem::unitsPerMeter), 0, 0 };
  Roller cylinder(config);

  // Rolling about its axis would show as spin about x, which a slide never has.
  float roll = 0.0f;
  for (int tick = 0; tick < 60; ++tick)
  {
    cylinder.run(1);
    roll = std::max(roll, std::fabs(cylinder.body->getAngularVelocity().x));
  }

  auto boxConfig = config;
  boxConfig.shape = Shape::box;
  boxConfig.rotation = { 0, 0, 0 };
  Roller box(boxConfig);
  box.run(60);

  EXPECT_GT(box.x(), 1.0f);
  EXPECT_NEAR(cylinder.x(), box.x(), 0.05f);
  EXPECT_LT(roll, 0.5f);
  EXPECT_LT(cylinder.speed(), restSpeed);

  // Positive control: pushed across its axis the same cylinder does turn about it.
  Roller across(pushed(Shape::cylinder));
  float acrossRoll = 0.0f;
  for (int tick = 0; tick < 10; ++tick)
  {
    across.run(1);
    acrossRoll = std::max(acrossRoll, std::fabs(across.body->getAngularVelocity().z));
  }
  EXPECT_GT(acrossRoll, 5.0f);
}

TEST(CylinderRolling, ACylinderStandingOnACapSlidesToAStopLikeABoxWithoutTipping)
{
  Config config;
  config.position = { 0, 2, 0 };
  config.rotation = { 0, 0, 0 };
  config.velocity = { 0.3f * std::sqrt(PhysicsSystem::unitsPerMeter), 0, 0 };
  Roller cylinder(config);
  config.shape = Shape::box;
  Roller box(config);

  float tilt = 0.0f;
  for (int tick = 0; tick < 60; ++tick)
  {
    cylinder.run(1);
    tilt = std::max(tilt, degreesBetween(cylinder.axis(), { 0, 1, 0 }));
  }
  box.run(60);

  EXPECT_GT(box.x(), 1.0f);
  EXPECT_NEAR(cylinder.x(), box.x(), 0.05f);
  EXPECT_LT(tilt, 1.0f);
  EXPECT_LT(cylinder.speed(), restSpeed);

  // Positive control: lying on its side the same push rolls it, so it stops somewhere else than the box does.
  auto lying = config;
  lying.shape = Shape::cylinder;
  lying.position = { 0, 1.5f, 0 };
  lying.rotation = { 90, 0, 0 };
  Roller rolling(lying);
  rolling.run(60);
  EXPECT_GT(std::fabs(rolling.x() - box.x()), 0.5f);
}

TEST(CylinderRolling, ACylinderOnAnEightDegreeRampRollsDownAndOneOnAGentleRampHolds)
{
  Config steep;
  steep.slopeDegrees = 8.0f;
  steep.position = glm::vec3(std::sin(glm::radians(8.0f)), std::cos(glm::radians(8.0f)), 0) * 1.5f;
  Roller rolling(steep);

  Config gentle = steep;
  gentle.slopeDegrees = 2.0f;
  gentle.position = glm::vec3(std::sin(glm::radians(2.0f)), std::cos(glm::radians(2.0f)), 0) * 1.5f;
  Roller holding(gentle);

  const float startX = rolling.x();
  const auto drift = runWatchingAxis(rolling, 120);
  holding.run(120);

  // The contact clip leaves a little wobble in the axis over thirty units of travel; a tipped or veering cylinder
  // is several times that.
  EXPECT_GT(rolling.x() - startX, 3.0f);
  EXPECT_LT(drift.tilt, 3.0f);
  EXPECT_LT(drift.veer, 3.0f);
  EXPECT_LT(std::fabs(holding.x() - gentle.position.x), 0.05f);
  EXPECT_TRUE(holding.isStill());
}
