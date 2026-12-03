#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "ContactSolver.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CylinderCollider.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <span>
#include <vector>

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

  // One solve of a cylinder pressed into the slab (top face y = 1) along its normal, from the contact points the
  // test gives, so the rolling setup is checked without the narrow phase choosing them.
  struct Solved {
    ContactSolver::CachedContact resolved;
    glm::vec3 spin{ 0 };
  };

  Solved solveCylinder(const glm::vec3& rotation, const glm::vec3& center, const glm::vec3& spin,
                       const std::vector<glm::vec3>& points, const glm::vec3& cachedRoll = glm::vec3(0))
  {
    const auto scene = makeScene();
    const auto ground = addObject(scene, "Ground", { 0, 0, 0 }, { 20, 1, 20 });
    const auto groundCollider = fixtures::addBoxCollider(ground);
    const auto object = addObject(scene, "Cylinder", center);
    transformOf(object)->setRotation(rotation);
    const auto collider = fixtures::addCylinderCollider(object, 0.5f, 2.0f);
    const auto body = addBody(object, false);
    body->setVelocity({ 0, -0.1f, 0 });
    body->setAngularVelocity(spin);

    ContactPair pair{ body.get(), nullptr, collider.get(), groundCollider.get(), {} };
    pair.contact.minimumTranslationVector = { 0, 0.001f, 0 };
    for (size_t i = 0; i < points.size(); ++i)
    {
      pair.contact.points[i] = points[i];
      pair.contact.depths[i] = 0.001f;
    }
    pair.contact.pointCount = static_cast<std::uint8_t>(points.size());

    ContactSolver::Cache previous;
    if (glm::length(cachedRoll) > 0.0f)
    {
      ContactSolver::CachedContact cached;
      cached.first = collider.get();
      cached.second = groundCollider.get();
      cached.normal = { 0, 1, 0 };
      cached.rollingImpulse = cachedRoll;
      cached.pointCount = static_cast<std::uint8_t>(points.size());
      for (size_t i = 0; i < points.size(); ++i)
      {
        cached.points[i] = { points[i], 0.25f, glm::vec3(0) };
      }
      previous.emplace(ContactSolver::keyOf(collider.get(), groundCollider.get()), cached);
    }

    std::vector<ContactSolver::CachedContact> resolved;
    ContactSolver::solve(std::span<const ContactPair>(&pair, 1), previous, resolved, 0.02f);

    return { resolved.at(0), body->getAngularVelocity() };
  }

  // A cylinder whose axis is tilted the given degrees from the contact normal, on the single rim point that touches.
  Solved solveTilted(const float degrees)
  {
    const float height = 1.0f + std::cos(glm::radians(degrees)) + 0.5f * std::sin(glm::radians(degrees));
    return solveCylinder({ 0, 0, degrees }, { 0, height, 0 }, { 0, 0, 40 }, { { 0, 1, 0 } });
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
  boxConfig.position = { 0, 2, 0 };
  Roller box(boxConfig);
  box.run(60);

  EXPECT_GT(box.x(), 1.0f);
  EXPECT_NEAR(cylinder.x(), box.x(), 0.01f);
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
  EXPECT_NEAR(cylinder.x(), box.x(), 0.01f);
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

  EXPECT_GT(rolling.x() - startX, 3.0f);
  EXPECT_LT(drift.tilt, 0.1f);
  EXPECT_LT(drift.veer, 0.1f);
  EXPECT_LT(std::fabs(holding.x() - gentle.position.x), 0.05f);
  EXPECT_TRUE(holding.isStill());
}

TEST(CylinderRolling, ACylinderOnACapKeepsNoRollingImpulseFromWhenItRolled)
{
  const glm::vec3 carried(0.3f, 0, 0);
  const std::vector<glm::vec3> capPoints = { { 0.5f, 1, 0 }, { -0.5f, 1, 0 }, { 0, 1, 0.5f }, { 0, 1, -0.5f } };
  const std::vector<glm::vec3> linePoints = { { 0, 1, -1 }, { 0, 1, 1 } };

  const auto standing = solveCylinder({ 0, 0, 0 }, { 0, 2, 0 }, glm::vec3(0), capPoints, carried);
  EXPECT_EQ(glm::length(standing.resolved.rollingImpulse), 0.0f);
  EXPECT_NEAR(glm::length(standing.spin), 0.0f, 1e-3f);

  // Positive control: lying on its side, the same carried impulse is still in use.
  const auto lying = solveCylinder({ 90, 0, 0 }, { 0, 1.5f, 0 }, glm::vec3(0), linePoints, carried);
  EXPECT_GT(glm::length(lying.resolved.rollingImpulse), 0.0f);
}

TEST(CylinderRolling, OnlyAContactWithinFortyFiveDegreesOfTheAxisIsFreeOfRollingResistance)
{
  const auto nearCap = solveTilted(30.0f);
  const auto nearSide = solveTilted(60.0f);

  EXPECT_EQ(nearCap.resolved.pointCount, 1);
  EXPECT_EQ(glm::length(nearCap.resolved.rollingImpulse), 0.0f);

  EXPECT_EQ(nearSide.resolved.pointCount, 1);
  EXPECT_GT(glm::length(nearSide.resolved.rollingImpulse), 0.0f);
  EXPECT_LT(glm::length(nearSide.spin), glm::length(nearCap.spin));
}

TEST(CylinderRolling, ATwoPointContactRestrictsTheRollToTheAxisOnlyWhenTheLineIsAlongIt)
{
  const glm::vec3 spin(40, 0, 0);
  const auto along = solveCylinder({ 90, 0, 0 }, { 0, 1.5f, 0 }, spin, { { 0, 1, -1 }, { 0, 1, 1 } });
  const auto across = solveCylinder({ 90, 0, 0 }, { 0, 1.5f, 0 }, spin, { { -0.3f, 1, 0 }, { 0.3f, 1, 0 } });

  // The axis is z, so a roll about x is not one the cylinder may make along a line: nothing resists it.
  EXPECT_EQ(along.resolved.pointCount, 2);
  EXPECT_EQ(glm::length(along.resolved.rollingImpulse), 0.0f);

  // Two points that are not along the axis do not hold it against pitching, so the roll about x is resisted.
  EXPECT_EQ(across.resolved.pointCount, 2);
  EXPECT_GT(std::fabs(across.resolved.rollingImpulse.x), 0.0f);
}
