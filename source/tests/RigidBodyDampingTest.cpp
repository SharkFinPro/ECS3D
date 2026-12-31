#include <gtest/gtest.h>

#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "bindings/BindingContext.h"
#include "bindings/RigidBodyBindings.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <cmath>
#include <limits>
#include <string>

namespace {
  using fixtures::addObject;
  using fixtures::makeScene;
  using physicsFixtures::addBody;

  struct Speeds {
    float linear;
    float angular;
  };

  // The speeds of a free body after one second of ticks of the given length, started at 2 and 90.
  Speeds afterOneSecond(const float tickLength, const float linearDamping, const float angularDamping)
  {
    const auto scene = makeScene();
    const auto body = addBody(addObject(scene, "Free", { 0, 0, 0 }), false);
    body->setLinearDamping(linearDamping);
    body->setAngularDamping(angularDamping);
    body->setVelocity({ 2.0f, 0.0f, 0.0f });
    body->setAngularVelocity({ 0.0f, 90.0f, 0.0f });

    const int ticks = static_cast<int>(std::lround(1.0f / tickLength));
    for (int tick = 0; tick < ticks; ++tick)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tickLength);
    }

    return { body->getVelocity().x, body->getAngularVelocity().y };
  }

  // In world units per second.
  float fallSpeedAfterFiveSeconds(const float linearDamping)
  {
    constexpr float tick = PhysicsSystem::referenceStep;

    const auto scene = makeScene();
    const auto body = addBody(addObject(scene, "Dropped", { 0, 0, 0 }), true);
    body->setLinearDamping(linearDamping);

    for (int step = 0; step < 250; ++step)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
    }

    return -body->getVelocity().y / tick;
  }

  nlohmann::json withoutDamping(nlohmann::json data)
  {
    data.erase("linearDamping");
    data.erase("angularDamping");

    return data;
  }
}

TEST(RigidBodyDamping, ANewBodyKeepsItsSpeedAndLosesSpinSlowly)
{
  const RigidBody body;

  EXPECT_FLOAT_EQ(body.getLinearDamping(), 0.0f);
  EXPECT_FLOAT_EQ(body.getAngularDamping(), 0.5f);
}

TEST(RigidBodyDamping, BothDecayByTheExponentialOverASecondAtAnyTickRate)
{
  for (const float tick : { PhysicsSystem::referenceStep, 0.1f })
  {
    const auto speeds = afterOneSecond(tick, 1.5f, 0.75f);

    EXPECT_NEAR(speeds.linear, 2.0f * std::exp(-1.5f), 1e-4f) << tick;
    EXPECT_NEAR(speeds.angular, 90.0f * std::exp(-0.75f), 1e-2f) << tick;
  }
}

TEST(RigidBodyDamping, AStepMovesByTheUndampedVelocityThenDamps)
{
  constexpr float damping = 2.0f;
  constexpr float tick = 0.1f;

  const auto scene = makeScene();
  const auto object = addObject(scene, "Free", { 0, 0, 0 });
  const auto body = addBody(object, false);
  body->setLinearDamping(damping);
  body->setVelocity({ 2.0f, 0.0f, 0.0f });

  PhysicsSystem::fixedUpdate(*scene.objectManager, tick);

  EXPECT_NEAR(fixtures::positionOf(object).x, 2.0f, 1e-5f);
  EXPECT_NEAR(body->getVelocity().x, 2.0f * std::exp(-damping * tick), 1e-5f);
}

TEST(RigidBodyDamping, ZeroDampingKeepsABodysSpeedAndSpinExactly)
{
  const auto kept = afterOneSecond(PhysicsSystem::referenceStep, 0.0f, 0.0f);
  EXPECT_EQ(kept.linear, 2.0f);
  EXPECT_EQ(kept.angular, 90.0f);

  // Positive control: the same run with damping does slow it.
  const auto damped = afterOneSecond(PhysicsSystem::referenceStep, 0.5f, 0.5f);
  EXPECT_LT(damped.linear, 1.5f);
  EXPECT_LT(damped.angular, 60.0f);
}

TEST(RigidBodyDamping, AFallingDampedBodyNearsItsTerminalSpeed)
{
  constexpr float damping = 2.0f;
  constexpr float tick = PhysicsSystem::referenceStep;
  // Gravity is added after the tick's damping, so the last tick's gain is still whole.
  const float terminal = 9.81f * PhysicsSystem::unitsPerMeter * tick / (1.0f - std::exp(-damping * tick));

  EXPECT_NEAR(fallSpeedAfterFiveSeconds(damping), terminal, terminal * 0.001f);
  // Positive control: undamped, the same fall is many times faster.
  EXPECT_GT(fallSpeedAfterFiveSeconds(0.0f), 5.0f * terminal);
}

TEST(RigidBodyDamping, NegativeValuesAreFlooredAtZero)
{
  RigidBody body;
  body.setLinearDamping(2.0f);

  body.setLinearDamping(-1.0f);
  body.setAngularDamping(-1.0f);

  EXPECT_FLOAT_EQ(body.getLinearDamping(), 0.0f);
  EXPECT_FLOAT_EQ(body.getAngularDamping(), 0.0f);
}

TEST(RigidBodyDamping, JsonAndTheWireCarryBothValues)
{
  RigidBody source;
  source.setLinearDamping(0.25f);
  source.setAngularDamping(3.0f);

  RigidBody loaded;
  loaded.loadFromJSON(source.serialize());
  EXPECT_FLOAT_EQ(loaded.getLinearDamping(), 0.25f);
  EXPECT_FLOAT_EQ(loaded.getAngularDamping(), 3.0f);

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());

  RigidBody unpacked;
  unpacked.unpack(reader);
  EXPECT_FLOAT_EQ(unpacked.getLinearDamping(), 0.25f);
  EXPECT_FLOAT_EQ(unpacked.getAngularDamping(), 3.0f);
  EXPECT_EQ(reader.remaining(), 0u);
}

TEST(RigidBodyDamping, AFileWithoutTheKeysLoadsTheDefaultsAndLeavesHeldValues)
{
  RigidBody source;
  source.setMass(3.0f);
  const auto older = withoutDamping(source.serialize());

  RigidBody fresh;
  fresh.loadFromJSON(older);
  EXPECT_FLOAT_EQ(fresh.getMass(), 3.0f);
  EXPECT_FLOAT_EQ(fresh.getLinearDamping(), 0.0f);
  EXPECT_FLOAT_EQ(fresh.getAngularDamping(), 0.5f);

  RigidBody held;
  held.setLinearDamping(1.0f);
  held.setAngularDamping(2.0f);
  held.loadFromJSON(older);
  EXPECT_FLOAT_EQ(held.getLinearDamping(), 1.0f);
  EXPECT_FLOAT_EQ(held.getAngularDamping(), 2.0f);
}

TEST(RigidBodyDamping, OnlyAChangeWakesASleeper)
{
  RigidBody body;
  body.sleep(0, 0);

  body.setLinearDamping(0.0f);
  body.setLinearDamping(-1.0f);
  body.setAngularDamping(0.5f);
  body.setAngularDamping(std::numeric_limits<float>::infinity());
  EXPECT_TRUE(body.isAsleep());

  body.setLinearDamping(1.0f);
  EXPECT_FALSE(body.isAsleep());

  body.sleep(0, 0);
  body.setAngularDamping(2.0f);
  EXPECT_FALSE(body.isAsleep());
}

TEST(RigidBodyDamping, ScriptsReadAndWriteBothAndOnlyAChangeIsReplicated)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Scripted", { 0, 0, 0 });
  const auto body = addBody(object, false);
  const auto uuid = uuids::to_string(object->getUUID());

  BindingContext::setObjectManager(scene.objectManager.get());
  static_cast<void>(BindingContext::takeComponentEdits());
  const auto bindings = RigidBodyBindingsProvider::getBindings();

  bindings.setLinearDamping(uuid.c_str(), 0.0f);
  bindings.setAngularDamping(uuid.c_str(), std::numeric_limits<float>::quiet_NaN());
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  bindings.setLinearDamping(uuid.c_str(), 0.25f);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  bindings.setAngularDamping(uuid.c_str(), 2.0f);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  EXPECT_FLOAT_EQ(body->getLinearDamping(), 0.25f);
  EXPECT_FLOAT_EQ(bindings.getLinearDamping(uuid.c_str()), 0.25f);
  EXPECT_FLOAT_EQ(bindings.getAngularDamping(uuid.c_str()), 2.0f);
  EXPECT_FLOAT_EQ(bindings.getAngularDamping("not-a-uuid"), 0.0f);

  BindingContext::setObjectManager(nullptr);
}
