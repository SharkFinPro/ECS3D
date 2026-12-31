#include <gtest/gtest.h>

#include "CenterOfMass.h"
#include "HingeJointFixtures.h"
#include "InertiaTensor.h"
#include "PhysicsSystem.h"
#include "bindings/BindingContext.h"
#include "bindings/RigidBodyBindings.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace {
  using fixtures::addObject;
  using fixtures::expectNear;
  using fixtures::transformOf;
  using namespace hingeFixtures;

  glm::vec3 centerOf(const Part& part)
  {
    return centerOfMass::worldOf(*part.body, *transformOf(part.object));
  }

  // A sphere of radius 0.5 floating with no damping.
  Part floatingBall(World& world, const std::string& name, const glm::vec3& position, const glm::vec3& center)
  {
    const auto ball = world.wheel(name, position, 1.0f);
    ball.body->setDoGravity(false);
    ball.body->setAngularDamping(0.0f);
    ball.body->setFriction(0.0f);
    ball.body->setCenterOfMass(center);

    return ball;
  }

  // The most a tall box on the floor tilts, and how far it is from upright at the end, after a push at its top.
  struct Tip {
    float maxTilt = 0.0f;
    float finalTilt = 0.0f;
  };

  Tip pushTallBox(const glm::vec3& center)
  {
    World world;
    const auto box = world.box("Tall", { 0, 1, 0 }, { 0.5f, 1.0f, 0.5f }, 10.0f);
    box.body->setCenterOfMass(center);
    box.body->setFriction(1.0f);
    world.run(ticksPerSecond);
    box.body->addPendingForce({ 1.6f, 0, 0 }, box.position() + glm::vec3(0, 1, 0), ForceMode::velocityChange);

    Tip tip;
    for (int i = 0; i < 12 * ticksPerSecond; ++i)
    {
      world.step();
      const auto up = box.orientation() * glm::vec3(0, 1, 0);
      tip.finalTilt = glm::degrees(std::acos(std::clamp(up.y, -1.0f, 1.0f)));
      tip.maxTilt = std::max(tip.maxTilt, tip.finalTilt);
    }

    return tip;
  }

  // Per unit mass, a ball of radius 0.5 about a point d from its middle.
  glm::mat3 ballInertiaAbout(const glm::vec3& d)
  {
    return glm::mat3(0.1f + glm::dot(d, d)) - glm::outerProduct(d, d);
  }

  struct Momentum {
    glm::vec3 linear{ 0 };
    glm::vec3 angular{ 0 };
    float energy = 0.0f;
  };

  // Of unit-mass balls of radius 0.5, in units per tick. offsets are each one's center of mass from its middle.
  Momentum momentumOf(const std::array<Part, 2>& balls)
  {
    Momentum total;
    for (const auto& ball : balls)
    {
      const auto velocity = ball.body->getVelocity();
      const auto spin = glm::radians(ball.body->getAngularVelocity()) * tick;
      const auto offset = ball.orientation() * ball.body->getCenterOfMass();
      const auto turning = ballInertiaAbout(offset) * spin;
      total.linear += velocity;
      total.angular += glm::cross(centerOf(ball), velocity) + turning;
      total.energy += 0.5f * (glm::dot(velocity, velocity) + glm::dot(spin, turning));
    }

    return total;
  }
}

TEST(RigidBodyCenterOfMass, ALowCenterRightsABoxThatTipsACenteredOne)
{
  const auto low = pushTallBox({ 0, -0.8f, 0 });
  EXPECT_GT(low.maxTilt, 10.0f);
  EXPECT_LT(low.finalTilt, 3.0f);

  EXPECT_GT(pushTallBox(glm::vec3(0)).finalTilt, 60.0f);
}

TEST(RigidBodyCenterOfMass, AFreeBodySpinsAboutItsCenterWhichKeepsItsCourse)
{
  World world(false);
  const auto ball = floatingBall(world, "Ball", { 0, 10, 0 }, { 1.0f, 0.5f, 0 });
  const glm::vec3 velocity(0.02f, 0.01f, 0.03f);
  ball.body->setVelocity(velocity);
  ball.body->setAngularVelocity({ 0, 0, 200 });
  const auto start = centerOf(ball);

  for (int i = 1; i <= 2 * ticksPerSecond; ++i)
  {
    world.step();
    expectNear("center", centerOf(ball), start + velocity * static_cast<float>(i), 1e-3f);
    EXPECT_NEAR(glm::length(ball.position() - centerOf(ball)), glm::length(glm::vec2(1.0f, 0.5f)), 1e-3f);
  }

  EXPECT_GT(glm::length(ball.position() - glm::vec3(0, 10, 0) - velocity * 100.0f), 0.5f);
  EXPECT_EQ(ball.body->getVelocity(), velocity);
}

TEST(RigidBodyCenterOfMass, GravityFallsOnTheCenterAndSoDoesNotSpinTheBody)
{
  World world(false);
  const auto ball = world.wheel("Ball", { 0, 100, 0 }, 1.0f);
  ball.body->setCenterOfMass({ 1.0f, 0, 0 });

  world.run(ticksPerSecond);

  EXPECT_EQ(ball.body->getAngularVelocity(), glm::vec3(0));
  EXPECT_LT(ball.position().y, 90.0f);
}

TEST(RigidBodyCenterOfMass, AForceAtTheCenterMakesNoSpinAndOneAtTheTransformPositionDoes)
{
  for (const bool atCenter : { true, false })
  {
    World world(false);
    const auto ball = floatingBall(world, "Ball", { 0, 10, 0 }, { 0, 1.0f, 0 });
    ball.body->addPendingForce({ 1, 0, 0 }, atCenter ? centerOf(ball) : ball.position(), ForceMode::velocityChange);
    world.step();

    EXPECT_GT(ball.body->getVelocity().x, 0.0f);
    if (atCenter)
    {
      EXPECT_EQ(ball.body->getAngularVelocity(), glm::vec3(0));
    }
    else
    {
      // Below the center, a push along x turns the ball about +z.
      EXPECT_GT(ball.body->getAngularVelocity().z, 1.0f);
    }
  }
}

TEST(RigidBodyCenterOfMass, TheInertiaIsTakenAboutTheCenter)
{
  World world(false);
  const auto ball = floatingBall(world, "Ball", { 0, 10, 0 }, glm::vec3(0));
  const auto& transform = *transformOf(ball.object);
  const auto centered = PhysicsSystem::worldInverseInertia(*ball.body, transform);
  ASSERT_TRUE(centered.has_value());
  EXPECT_NEAR((*centered)[0][0], 10.0f, 1e-3f);

  // No tick between: what was worked out for the old center must not be handed back.
  ball.body->setCenterOfMass({ 0, 1.0f, 0 });
  const auto offset = PhysicsSystem::worldInverseInertia(*ball.body, transform);
  ASSERT_TRUE(offset.has_value());
  EXPECT_NEAR((*offset)[0][0], 1.0f / 1.1f, 1e-3f);
  EXPECT_NEAR((*offset)[1][1], 10.0f, 1e-3f);
  EXPECT_NEAR((*offset)[2][2], 1.0f / 1.1f, 1e-3f);
}

TEST(RigidBodyCenterOfMass, ABodyWithNoColliderTakesItsInertiaAboutTheCenterToo)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Bare", { 0, 0, 0 }, glm::vec3(1));
  const auto body = fixtures::addRigidBody(object);
  body->setCenterOfMass({ 0, 2.0f, 0 });

  const auto inverse = PhysicsSystem::worldInverseInertia(*body, *transformOf(object));

  // A cube of half extent 1 has 2/3 about its middle, and 4 more about an axis 2 away.
  ASSERT_TRUE(inverse.has_value());
  EXPECT_NEAR((*inverse)[0][0], 1.0f / (2.0f / 3.0f + 4.0f), 1e-4f);
  EXPECT_NEAR((*inverse)[1][1], 1.5f, 1e-4f);
}

TEST(RigidBodyCenterOfMass, ACollisionKeepsMomentumAngularMomentumAndEnergy)
{
  World world(false);
  const std::array<Part, 2> balls{
    floatingBall(world, "Left", { -0.5908f, 10, 0 }, { 0.1f, 0.4f, 0 }),
    floatingBall(world, "Right", { 0.5908f, 10.3f, 0.2f }, { 0, -0.3f, 0.3f })
  };
  balls[0].body->setVelocity({ 0.15f, 0, 0 });
  balls[1].body->setVelocity({ -0.1f, 0, 0 });
  // They start a hair short of touching after this step's move, so next to no push moves them after the impulse.
  const auto before = momentumOf(balls);

  world.step();

  const auto after = momentumOf(balls);
  EXPECT_GT(glm::length(balls[0].body->getAngularVelocity()), 10.0f);
  expectNear("linear", after.linear, before.linear, 1e-4f);
  expectNear("angular", after.angular, before.angular, 1e-3f);
  EXPECT_NEAR(after.energy, before.energy, 0.01f * before.energy);
}

TEST(RigidBodyCenterOfMass, PushingABodyOutOfOverlapTurnsItAboutItsCenter)
{
  World world(false);
  const auto block = addObject(world.scene, "Block", { 1.0f, 9.0f, 0 }, { 0.5f, 0.6f, 1.0f });
  fixtures::addBoxCollider(block);
  const auto box = world.box("Held", { 0, 10, 0 }, { 1.0f, 0.5f, 0.5f }, 1.0f);
  box.body->setDoGravity(false);
  box.body->setLockedMovement(axisLock::all);
  box.body->setCenterOfMass({ -0.6f, 0, 0 });
  const auto center = centerOf(box);

  // The solve alone: the only move is the push out of the block, and the center is locked.
  world.collisions.fixedUpdate(*world.scene.objectManager, tick);

  EXPECT_GT(glm::length(box.position() - glm::vec3(0, 10, 0)), 1e-3f);
  expectNear("center", centerOf(box), center, 1e-4f);
}

TEST(RigidBodyCenterOfMass, AHingedBodySettlesWithItsCenterUnderTheHinge)
{
  World world(false);
  const auto ball = world.wheel("Pendulum", { 0, 10, 0 }, 1.0f);
  ball.body->setCenterOfMass({ 1.0f, 0, 0 });
  hinge(ball, {}, glm::vec3(0), { 0, 0, 1 });

  world.run(30 * ticksPerSecond);

  expectNear("center", centerOf(ball), { 0, 9, 0 }, 0.05f);
  EXPECT_NEAR(glm::length(ball.position() - glm::vec3(0, 10, 0)), 0.0f, maxGap);
}

TEST(RigidBodyCenterOfMass, TheCenterTurnsAndScalesWithTheObjectAndItsParents)
{
  World world(false);
  const auto root = addObject(world.scene, "Root", { 1, 2, 3 }, glm::vec3(2));
  transformOf(root)->setRotation({ 0, 90, 0 });
  const auto part = world.wheel("Child", { 0, 5, 0 }, 1.0f, root);
  part.body->setDoGravity(false);
  part.body->setAngularDamping(0.0f);
  transformOf(part.object)->setRotation({ 0, 0, 90 });
  part.body->setCenterOfMass({ 0.5f, 0, 0 });

  // Its own turn takes local x to y, and the root's scale doubles it.
  const auto start = centerOf(part);
  expectNear("placed", start, part.position() + glm::vec3(0, 1, 0), 1e-4f);

  const glm::vec3 velocity(0.02f, 0, 0.01f);
  part.body->setVelocity(velocity);
  part.body->setAngularVelocity({ 130, 40, 70 });
  world.run(ticksPerSecond);

  expectNear("center", centerOf(part), start + velocity * static_cast<float>(ticksPerSecond), 1e-3f);
  EXPECT_NEAR(glm::length(part.position() - centerOf(part)), 1.0f, 1e-3f);
}

TEST(RigidBodyCenterOfMass, ABodyRestingOffItsMiddleSleepsAndMovingTheCenterWakesIt)
{
  World world;
  const auto box = world.box("Box", { 0, 0.5f, 0 }, glm::vec3(0.5f), 1.0f);
  box.body->setCenterOfMass({ 0.4f, -0.5f, 0.2f });

  world.run(4 * ticksPerSecond);
  ASSERT_TRUE(box.body->isAsleep());

  box.body->setCenterOfMass({ 0.4f, -0.5f, 0.2f });
  EXPECT_TRUE(box.body->isAsleep());
  box.body->setCenterOfMass({ 0, 0, 0 });
  EXPECT_FALSE(box.body->isAsleep());
}

TEST(RigidBodyCenterOfMass, AnOffsetBodyPushedAtItsCenterWhileMovingGainsNoSpin)
{
  World world(false);
  const auto part = floatingBall(world, "Ball", { 0, 5, 0 }, { 1, 0, 0 });
  part.body->setVelocity({ 0.2f, 0, 0.1f });
  part.body->addPendingForce({ 0, 0, 1 }, centerOf(part), ForceMode::velocityChange);

  world.step();

  EXPECT_LT(glm::length(part.body->getAngularVelocity()), 1e-2f);
  // Positive control: the push landed.
  EXPECT_GT(part.body->getVelocity().z, 0.11f);
}

// What a body with no center of mass set does. Short, slow and clear of everything, so that compilers agree.
TEST(RigidBodyCenterOfMass, ACenteredBodyMovesAsRecorded)
{
  World world(false);
  const auto tall = world.box("Tall", { 6, 20, 0 }, { 0.5f, 2.0f, 0.5f }, 10.0f);
  tall.body->addPendingForce({ 0.25f, 0, 0 }, { 5.5f, 22.0f, 0.4f }, ForceMode::velocityChange);

  world.run(10);

  expectNear("tall", tall.position(), { 6.225001f, 19.117098f, 0.0f }, 1e-3f);
  expectNear("tall turn", tall.orientation() * glm::vec3(0, 1, 0), { 0.287177f, 0.954789f, -0.076859f }, 1e-3f);
  expectNear("tall spin", tall.body->getAngularVelocity(), { 0.0f, 157.093124f, -92.40776f }, 0.05f);
}

TEST(RigidBodyCenterOfMass, JsonCarriesTheCenterAndAnAbsentKeyKeepsIt)
{
  RigidBody source;
  source.setCenterOfMass({ 1, -2, 3 });
  EXPECT_EQ(source.serialize().at("centerOfMass"), nlohmann::json({ 1.0f, -2.0f, 3.0f }));

  RigidBody loaded;
  auto data = source.serialize();
  data.erase("centerOfMass");
  loaded.loadFromJSON(data);
  EXPECT_EQ(loaded.getCenterOfMass(), glm::vec3(0));
  loaded.loadFromJSON(source.serialize());
  EXPECT_EQ(loaded.getCenterOfMass(), glm::vec3(1, -2, 3));
  loaded.loadFromJSON(data);
  EXPECT_EQ(loaded.getCenterOfMass(), glm::vec3(1, -2, 3));
}

TEST(RigidBodyCenterOfMass, ScriptsReadAndWriteTheCenterAndOnlyAChangeIsReplicated)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Scripted", { 0, 0, 0 });
  const auto body = fixtures::addRigidBody(object);
  const auto uuid = uuids::to_string(object->getUUID());

  BindingContext::setObjectManager(scene.objectManager.get());
  static_cast<void>(BindingContext::takeComponentEdits());
  const auto bindings = RigidBodyBindingsProvider::getBindings();

  bindings.setCenterOfMass(uuid.c_str(), 0, 0, 0);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
  bindings.setCenterOfMass(uuid.c_str(), 1, 2, 3);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  EXPECT_EQ(body->getCenterOfMass(), glm::vec3(1, 2, 3));

  float x = 0, y = 0, z = 0;
  bindings.getCenterOfMass(uuid.c_str(), &x, &y, &z);
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(1, 2, 3));

  BindingContext::setObjectManager(nullptr);
}

TEST(RigidBodyCenterOfMass, ScriptsReadTheWorldCenterFromTheObjectThatHoldsTheBody)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Owner", { 10, 2, 0 });
  const auto transform = object->getComponent<Transform>(ComponentType::transform);
  transform->setRotation({ 0, 90, 0 });
  transform->setScale({ 2, 2, 2 });
  fixtures::addRigidBody(object)->setCenterOfMass({ 1, 3, 0 });
  const auto child = fixtures::addChildObject(scene, "Child", object);

  BindingContext::setObjectManager(scene.objectManager.get());
  const auto bindings = RigidBodyBindingsProvider::getBindings();

  for (const auto& asked : { object, child })
  {
    glm::vec3 center(0);
    bindings.getWorldCenterOfMass(uuids::to_string(asked->getUUID()).c_str(), &center.x, &center.y, &center.z);
    fixtures::expectNear("center", center, { 10, 8, -2 }, 1e-4f);
  }

  glm::vec3 none(1);
  bindings.getWorldCenterOfMass("not-a-uuid", &none.x, &none.y, &none.z);
  EXPECT_EQ(none, glm::vec3(0));

  BindingContext::setObjectManager(nullptr);
}
