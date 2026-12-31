#include <gtest/gtest.h>

#include "TestScene.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>

// Where a pending force acts: a body's push point against its position, velocity and turning.
namespace {
  using namespace physicsFixtures;
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::transformOf;

  struct Pushed {
    glm::vec3 velocity;
    glm::vec3 spin;
  };

  // One velocity change of (0, 0, 1) at the given offset from the center of a sphere moving as told.
  Pushed pushOnce(const glm::vec3& velocity, const glm::vec3& spin, const glm::vec3& offset)
  {
    const auto scene = makeScene();
    const auto object = addObject(scene, "Pushed", { 1, 2, 3 });
    fixtures::addSphereCollider(object, 0.5f);
    const auto body = addBody(object, false);
    body->setVelocity(velocity);
    body->setAngularVelocity(spin);
    body->addPendingForce({ 0, 0, 1 }, transformOf(object)->getPosition() + offset, ForceMode::velocityChange);

    PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

    return { body->getVelocity(), body->getAngularVelocity() };
  }
}

TEST(PhysicsIntegration, APushAtTheCenterOfAMovingBodyDoesNotSpinIt)
{
  const auto pushed = pushOnce({ 0.2f, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 });

  EXPECT_EQ(pushed.spin, glm::vec3(0));
  EXPECT_GT(pushed.velocity.z, 0.0f);
}

TEST(PhysicsIntegration, AnOffCenterPushSpinsAMovingBodyAsItDoesAStillOne)
{
  const auto still = pushOnce({ 0, 0, 0 }, { 0, 0, 0 }, { 0.4f, 0, 0 });
  const auto moving = pushOnce({ 0.2f, -0.1f, 0.3f }, { 0, 0, 0 }, { 0.4f, 0, 0 });

  ASSERT_GT(glm::length(still.spin), 1.0f);
  EXPECT_LT(glm::length(moving.spin - still.spin), 1e-2f);
}

TEST(PhysicsIntegration, AForcePositionTurnsWithATurningBody)
{
  constexpr float spin = 300.0f;
  const auto still = pushOnce({ 0, 0, 0 }, { 0, 0, 0 }, { 0.4f, 0, 0 });
  const auto turning = pushOnce({ 0, 0, 0 }, { 0, 0, spin }, { 0.4f, 0, 0 });
  const auto unpushed = pushOnce({ 0, 0, 0 }, { 0, 0, spin }, { 0, 0, 0 });

  const auto gained = turning.spin - unpushed.spin;
  const auto expected = glm::angleAxis(glm::radians(spin * dt), glm::vec3(0, 0, 1)) * still.spin;
  EXPECT_LT(glm::length(gained - expected), glm::length(still.spin) * 1e-3f);
}

TEST(PhysicsIntegration, APushOnABodyHeldShortOfAWallActsWhereItIs)
{
  const auto spinAfter = [](const float speed)
  {
    const auto scene = makeScene();
    const auto wall = addObject(scene, "Wall", { 2, 0, 0 });
    transformOf(wall)->setScale({ 0.1f, 4, 4 });
    fixtures::addBoxCollider(wall);
    const auto object = addObject(scene, "Ball", { 0, 0, 0 });
    fixtures::addSphereCollider(object, 0.5f);
    const auto body = addBody(object, false);
    body->setVelocity({ speed, 0, 0 });
    body->addPendingForce({ 0, 0, 1 }, { 0.4f, 0, 0 }, ForceMode::velocityChange);
    PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

    // Not swept yet, the move into the wall waits.
    EXPECT_EQ(transformOf(object)->getPosition(), glm::vec3(0));
    return body->getAngularVelocity();
  };

  const auto still = spinAfter(0.0f);
  ASSERT_GT(glm::length(still), 1.0f);
  EXPECT_EQ(spinAfter(3.0f), still);
}

TEST(PhysicsIntegration, APushAtTheCenterOfAChildCarriedByItsParentsStepDoesNotSpinIt)
{
  const auto scene = makeScene();
  const auto parent = addObject(scene, "Parent", { 0, 0, 0 });
  addBody(parent, false)->setVelocity({ 0.2f, 0, 0 });
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  transformOf(child)->setPosition({ 0, 3, 0 });
  fixtures::addSphereCollider(child, 0.5f);
  const auto body = addBody(child, false);
  body->addPendingForce({ 0, 0, 1 }, transformOf(child)->getPosition(), ForceMode::velocityChange);
  const auto before = transformOf(child)->getPosition();

  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

  ASSERT_GT(transformOf(child)->getPosition().x, before.x + 0.1f);
  EXPECT_EQ(body->getAngularVelocity(), glm::vec3(0));
}

TEST(PhysicsIntegration, APushOnABodyAnotherObjectTookOverIsMeasuredFromItsOwner)
{
  const auto scene = makeScene();
  const auto first = addObject(scene, "First", { 0, 0, 0 });
  fixtures::addSphereCollider(first, 0.5f);
  const auto body = addBody(first, false);
  const auto owner = addObject(scene, "Owner", { 5, 0, 0 });
  fixtures::addSphereCollider(owner, 0.5f);
  owner->addComponent(body);
  ASSERT_EQ(body->getOwner(), owner.get());
  body->addPendingForce({ 0, 0, 1 }, transformOf(owner)->getPosition(), ForceMode::velocityChange);

  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

  EXPECT_EQ(body->getAngularVelocity(), glm::vec3(0));
}

TEST(PhysicsIntegration, APushWakesASleeperAndActsWhereItIs)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Sleeper", { 1, 2, 3 });
  fixtures::addSphereCollider(object, 0.5f);
  const auto body = addBody(object, false);
  body->sleep(transformOf(object)->getWorldUpdateID(), 0);
  ASSERT_TRUE(body->isAsleep());

  body->addPendingForce({ 0, 0, 1 }, transformOf(object)->getPosition() + glm::vec3(0.4f, 0, 0),
                        ForceMode::velocityChange);
  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

  EXPECT_FALSE(body->isAsleep());
  const auto expected = pushOnce({ 0, 0, 0 }, { 0, 0, 0 }, { 0.4f, 0, 0 }).spin;
  EXPECT_LT(glm::length(body->getAngularVelocity() - expected), 1e-2f);
}
