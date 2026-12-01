#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "InertiaTensor.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/CylinderCollider.h"

#include <algorithm>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace {
  using namespace physicsFixtures;
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::transformOf;

  // A wide static slab whose top face is y = 1.
  void addGround(const fixtures::Scene& scene)
  {
    const auto ground = addObject(scene, "Ground", { 0, 0, 0 });
    transformOf(ground)->setScale({ 10, 1, 10 });
    fixtures::addBoxCollider(ground);
  }

  struct Dropped {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
  };

  // A cylinder of radius 0.5 and height 1.
  Dropped addCylinderBody(const fixtures::Scene& scene, const glm::vec3& position,
                          const glm::vec3& rotation = glm::vec3(0))
  {
    const auto object = addObject(scene, "Cylinder", position);
    transformOf(object)->setRotation(rotation);
    fixtures::addCylinderCollider(object, 0.5f, 1.0f);

    return { object, addBody(object, true) };
  }

  void run(const fixtures::Scene& scene, CollisionSystem& collisions, const int ticks)
  {
    for (int tick = 0; tick < ticks; ++tick)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, dt);
      collisions.fixedUpdate(*scene.objectManager, dt);
    }
  }

  glm::vec3 axisOf(const Dropped& cylinder)
  {
    return localUpOf(transformOf(cylinder.object)->getRotation());
  }

  float degreesFromUp(const Dropped& cylinder)
  {
    return glm::degrees(std::acos(std::clamp(axisOf(cylinder).y, -1.0f, 1.0f)));
  }

  float degreesFromHorizontal(const Dropped& cylinder)
  {
    return glm::degrees(std::asin(std::clamp(std::fabs(axisOf(cylinder).y), 0.0f, 1.0f)));
  }

  bool isStill(const Dropped& cylinder)
  {
    return cylinder.body->isAsleep() || glm::length(cylinder.body->getVelocity()) < 1e-3f;
  }

  void expectMatrix(const glm::mat3& actual, const glm::mat3& expected)
  {
    for (int column = 0; column < 3; ++column)
    {
      for (int row = 0; row < 3; ++row)
      {
        EXPECT_NEAR(actual[column][row], expected[column][row], 1e-4f) << "entry " << column << "," << row;
      }
    }
  }
}

TEST(CylinderPhysics, ACylinderDroppedCapDownSettlesUprightOnTheBox)
{
  const auto scene = makeScene();
  addGround(scene);
  const auto cylinder = addCylinderBody(scene, { 0, 3, 0 });
  CollisionSystem collisions;

  run(scene, collisions, 300);

  const auto position = transformOf(cylinder.object)->getPosition();
  EXPECT_LT(degreesFromUp(cylinder), 1.0f);
  EXPECT_NEAR(position.y, 1.5f, 0.03f);
  EXPECT_NEAR(position.x, 0.0f, 0.05f);
  EXPECT_NEAR(position.z, 0.0f, 0.05f);
  EXPECT_TRUE(isStill(cylinder));
}

TEST(CylinderPhysics, ACylinderDroppedOnItsSideSettlesOnItsSide)
{
  const auto scene = makeScene();
  addGround(scene);
  const auto cylinder = addCylinderBody(scene, { 0, 3, 0 }, { 0, 0, 90 });
  CollisionSystem collisions;

  run(scene, collisions, 300);

  const auto position = transformOf(cylinder.object)->getPosition();
  EXPECT_LT(degreesFromHorizontal(cylinder), 1.0f);
  EXPECT_NEAR(position.y, 1.5f, 0.03f);
  EXPECT_NEAR(position.x, 0.0f, 0.1f);
  EXPECT_NEAR(position.z, 0.0f, 0.1f);
  EXPECT_TRUE(isStill(cylinder));
}

TEST(CylinderPhysics, WithNoGroundTheSameCylinderKeepsFalling)
{
  // Positive control for the two tests above: the rest height they measure comes from the box.
  const auto scene = makeScene();
  const auto cylinder = addCylinderBody(scene, { 0, 3, 0 });
  CollisionSystem collisions;

  run(scene, collisions, 50);

  EXPECT_LT(transformOf(cylinder.object)->getPosition().y, 2.0f);
}

TEST(CylinderPhysics, TwoCylindersStackedCapOnCapStayStanding)
{
  const auto scene = makeScene();
  addGround(scene);
  const auto lower = addCylinderBody(scene, { 0, 1.5f, 0 });
  const auto upper = addCylinderBody(scene, { 0, 2.52f, 0 });
  CollisionSystem collisions;

  run(scene, collisions, 300);

  const auto lowerPosition = transformOf(lower.object)->getPosition();
  const auto upperPosition = transformOf(upper.object)->getPosition();
  EXPECT_LT(degreesFromUp(lower), 1.0f);
  EXPECT_LT(degreesFromUp(upper), 1.0f);
  EXPECT_NEAR(lowerPosition.y, 1.5f, 0.05f);
  EXPECT_NEAR(upperPosition.y, 2.5f, 0.05f);
  EXPECT_NEAR(upperPosition.x, 0.0f, 0.05f);
  EXPECT_NEAR(upperPosition.z, 0.0f, 0.05f);
  EXPECT_TRUE(isStill(lower));
  EXPECT_TRUE(isStill(upper));
}

TEST(CylinderPhysics, ACylinderStackedPastTheEdgeOfTheOneBelowTipsOffInsteadOfHovering)
{
  // Along a sample direction of the cap and diagonal to it: each puts the upper center past the lower cap's rim (0.5).
  for (const glm::vec2 offset : { glm::vec2(0.8f, 0.0f), glm::vec2(0.566f, 0.566f) })
  {
    SCOPED_TRACE(::testing::Message() << "offset " << offset.x << " " << offset.y);

    const auto scene = makeScene();
    addGround(scene);
    addCylinderBody(scene, { 0, 1.5f, 0 });
    const auto upper = addCylinderBody(scene, { offset.x, 2.52f, offset.y });
    CollisionSystem collisions;

    run(scene, collisions, 300);

    EXPECT_LT(transformOf(upper.object)->getPosition().y, 2.3f);
  }
}

TEST(CylinderInertia, AnUprightCylinderHasTheTextbookMomentsAboutAndAcrossItsAxis)
{
  constexpr float radius = 0.5f;
  constexpr float halfHeight = 0.75f;

  const auto shape = inertia::cylinder({ 0, 0, 0 }, { 0, 1, 0 }, halfHeight, radius);
  EXPECT_NEAR(shape.volume, glm::pi<float>() * radius * radius * 2.0f * halfHeight, 1e-4f);

  const std::array shapes{ shape };
  const float aboutAxis = radius * radius / 2.0f;
  const float acrossAxis = radius * radius / 4.0f + halfHeight * halfHeight / 3.0f;
  expectMatrix(inertia::tensorAbout(shapes, glm::vec3(0)), glm::mat3(acrossAxis, 0, 0, 0, aboutAxis, 0, 0, 0, acrossAxis));
}

TEST(CylinderInertia, ATiltedCylinderSpinsAboutItsAxisAtTheAxialMoment)
{
  constexpr float radius = 0.4f;
  constexpr float halfHeight = 0.6f;
  const glm::vec3 axis = glm::normalize(glm::vec3(1, 2, 2));

  const auto shape = inertia::cylinder({ 0, 0, 0 }, axis, halfHeight, radius);
  const std::array shapes{ shape };
  const auto tensor = inertia::tensorAbout(shapes, glm::vec3(0));

  const float aboutAxis = radius * radius / 2.0f;
  const float acrossAxis = radius * radius / 4.0f + halfHeight * halfHeight / 3.0f;
  EXPECT_NEAR(glm::dot(axis, tensor * axis), aboutAxis, 1e-4f);

  const glm::vec3 perpendicular = glm::normalize(glm::cross(axis, glm::vec3(0, 0, 1)));
  EXPECT_NEAR(glm::dot(perpendicular, tensor * perpendicular), acrossAxis, 1e-4f);
  expectMatrix(tensor, glm::mat3(acrossAxis) + (aboutAxis - acrossAxis) * glm::outerProduct(axis, axis));
}

TEST(CylinderInertia, ACylinderWithNoVolumeHasNoDistribution)
{
  EXPECT_EQ(inertia::cylinder({ 0, 0, 0 }, { 0, 1, 0 }, 0.0f, 0.5f).volume, 0.0f);
  EXPECT_EQ(inertia::cylinder({ 0, 0, 0 }, { 0, 1, 0 }, 0.5f, 0.0f).volume, 0.0f);
}

TEST(CylinderInertia, ABodyWithACylinderColliderTakesItsTensorFromTheCylinder)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Cylinder", { 0, 0, 0 });
  transformOf(object)->setRotation({ 0, 0, 90 });
  fixtures::addCylinderCollider(object, 0.5f, 1.5f);
  const auto body = addBody(object, true);

  // Turned a quarter about z, the axis lies along x.
  const float aboutAxis = 0.5f * 0.5f / 2.0f;
  const float acrossAxis = 0.5f * 0.5f / 4.0f + 0.75f * 0.75f / 3.0f;
  const glm::mat3 expected(aboutAxis, 0, 0, 0, acrossAxis, 0, 0, 0, acrossAxis);

  expectMatrix(inertia::worldTensor(object.get(), *transformOf(object)), expected);

  const auto inverse = PhysicsSystem::worldInverseInertia(*body, *transformOf(object));
  ASSERT_TRUE(inverse.has_value());
  expectMatrix(*inverse, glm::inverse(expected));
}
