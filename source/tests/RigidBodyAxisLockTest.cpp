#include <gtest/gtest.h>

#include "HingeJointFixtures.h"
#include "InertiaTensor.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "WireTypes.h"
#include "bindings/BindingContext.h"
#include "bindings/RigidBodyBindings.h"

#include <Protocol.h>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace {
  using fixtures::addObject;
  using fixtures::transformOf;
  using namespace hingeFixtures;

  constexpr std::uint8_t everyAxis = axisLock::all;
  constexpr std::uint8_t tipping = axisLock::x | axisLock::z;

  float tiltDegreesOf(const Part& part)
  {
    const auto up = part.orientation() * glm::vec3(0, 1, 0);

    return glm::degrees(std::acos(std::clamp(up.y, -1.0f, 1.0f)));
  }

  struct Shove {
    float maxTilt = 0.0f;
    float maxYaw = 0.0f;
  };

  // A tall box on the floor, shoved hard at a top corner.
  Shove shoveTallBox(const std::uint8_t lockedRotation)
  {
    World world;
    const auto box = world.box("Tall", { 0, 2, 0 }, { 0.5f, 2.0f, 0.5f }, 10.0f);
    box.body->setLockedRotation(lockedRotation);
    box.body->addPendingForce({ 8, 0, 0 }, { -0.5f, 4.0f, 0.4f }, ForceMode::velocityChange);

    Shove shove;
    for (int i = 0; i < 3 * ticksPerSecond; ++i)
    {
      world.step();
      const auto forward = box.orientation() * glm::vec3(1, 0, 0);
      shove.maxTilt = std::max(shove.maxTilt, tiltDegreesOf(box));
      shove.maxYaw = std::max(shove.maxYaw, std::fabs(glm::degrees(std::atan2(-forward.z, forward.x))));
    }

    return shove;
  }

  // A ball thrown into a puck at an angle to the x axis, both floating.
  Part struckPuck(World& world, const std::uint8_t lockedMovement)
  {
    const auto puck = world.wheel("Puck", { 0, 10, 0 }, 1.0f);
    const auto ball = world.wheel("Ball", { -2, 10, -0.4f }, 1.0f);
    puck.body->setDoGravity(false);
    ball.body->setDoGravity(false);
    puck.body->setLockedMovement(lockedMovement);
    ball.body->setVelocity({ 0.2f, 0.0f, 0.02f });

    return puck;
  }

  // How far the top of a stack, heavy on light, sits above the surface it stands on after three seconds.
  float stackHeight(const bool onLockedBody)
  {
    World world(!onLockedBody);
    if (onLockedBody)
    {
      const auto base = world.box("Base", { 0, -1, 0 }, { 40, 1, 40 }, 1.0f);
      base.body->setLockedMovement(everyAxis);
      base.body->setLockedRotation(everyAxis);
    }

    Part top;
    for (int i = 0; i < 8; ++i)
    {
      top = world.box("Box" + std::to_string(i), { 0, 0.5f + static_cast<float>(i), 0 }, glm::vec3(0.5f),
                      i < 4 ? 1.0f : 20.0f);
    }
    world.run(3 * ticksPerSecond);

    return top.position().y;
  }

  // A box on a floor turned by floorDegrees about z, half a unit into it and locked against every turn.
  Part sunkBox(World& world, const float floorDegrees)
  {
    transformOf(world.floor)->setRotation({ 0, 0, floorDegrees });
    const auto box = world.box("Sunk", { 0, 0.5f, 0 }, glm::vec3(1), 10.0f);
    box.body->setLockedMovement(axisLock::y);
    box.body->setLockedRotation(everyAxis);

    return box;
  }

  nlohmann::json withoutLocks(nlohmann::json data)
  {
    data.erase("lockedMovement");
    data.erase("lockedRotation");

    return data;
  }
}

TEST(RigidBodyAxisLock, ATallBoxLockedAboutXAndZNeverTiltsButStillYaws)
{
  const auto locked = shoveTallBox(tipping);
  EXPECT_LT(locked.maxTilt, 0.05f);
  EXPECT_GT(locked.maxYaw, 10.0f);

  // Positive control: the same shove tips the box over.
  EXPECT_GT(shoveTallBox(0).maxTilt, 45.0f);
}

TEST(RigidBodyAxisLock, ABodyTurningAboutYOnlyStaysUprightThroughManyTurns)
{
  World world(false);
  const auto body = world.box("Platform", { 0, 5, 0 }, { 2.0f, 0.2f, 1.0f }, 10.0f);
  body.body->setDoGravity(false);
  body.body->setAngularDamping(0.0f);
  body.body->setLockedRotation(tipping);
  body.body->setAngularVelocity({ 0, 217, 0 });

  float worst = 0.0f;
  for (int i = 0; i < 20 * ticksPerSecond; ++i)
  {
    world.step();
    worst = std::max(worst, tiltDegreesOf(body));
  }

  EXPECT_LT(worst, 0.5f);
  EXPECT_FLOAT_EQ(body.body->getAngularVelocity().y, 217.0f);
}

TEST(RigidBodyAxisLock, ABodyLockedAlongZStaysInItsPlaneWhenHitAtAnAngle)
{
  World world(false);
  const auto puck = struckPuck(world, axisLock::z);
  world.run(ticksPerSecond);

  EXPECT_FLOAT_EQ(puck.position().z, 0.0f);
  EXPECT_FLOAT_EQ(puck.body->getVelocity().z, 0.0f);
  EXPECT_GT(puck.position().x, 1.0f);

  World control(false);
  const auto free = struckPuck(control, 0);
  control.run(ticksPerSecond);
  EXPECT_GT(std::fabs(free.position().z), 0.1f);
}

TEST(RigidBodyAxisLock, ABodyLockedAlongYDoesNotFallAndHoldsWhatIsDroppedOnIt)
{
  World world;
  const auto platform = world.box("Platform", { 0, 5, 0 }, { 3.0f, 0.5f, 3.0f }, 10.0f);
  platform.body->setLockedMovement(axisLock::y);
  // Nothing rights a platform that may tip, so an off-center load would roll off it.
  platform.body->setLockedRotation(tipping);
  const auto box = world.box("Box", { 0.3f, 7.5f, 0.2f }, glm::vec3(0.5f), 10.0f);

  world.run(6 * ticksPerSecond);

  EXPECT_FLOAT_EQ(platform.position().y, 5.0f);
  EXPECT_FALSE(platform.body->isFalling());
  EXPECT_NEAR(box.position().y, 6.0f, 0.02f);
  EXPECT_LT(glm::length(box.body->getVelocity()), 1e-3f);
  EXPECT_TRUE(box.body->isAsleep());
  EXPECT_TRUE(platform.body->isAsleep());

  platform.body->setLockedMovement(0);
  world.run(ticksPerSecond);
  EXPECT_LT(platform.position().y, 4.0f);
}

TEST(RigidBodyAxisLock, ATurnedBodyAnswersAboutItsFreeAxisWithTheInertiaAboutThatAxis)
{
  World world(false);
  const auto bar = world.box("Bar", { 0, 10, 0 }, { 3.0f, 0.4f, 0.6f }, 10.0f);
  transformOf(bar.object)->setRotation({ 20, 10, 35 });
  bar.body->setLockedRotation(tipping);

  const auto tensor = inertia::worldTensor(bar.body->getOwner(), *transformOf(bar.object));
  const glm::vec3 arm(1.0f, 0.5f, 0.7f);
  const glm::vec3 change(0.02f, 0.01f, -0.05f);
  const float torque = glm::cross(arm, change).y;
  PhysicsSystem::applyVelocityChange(*bar.body, *transformOf(bar.object), change, bar.position() + arm, tick);

  const float expected = glm::degrees(torque / tensor[1][1]) / tick;
  EXPECT_NEAR(bar.body->getAngularVelocity().y, expected, std::fabs(expected) * 1e-3f);
  EXPECT_FLOAT_EQ(bar.body->getAngularVelocity().x, 0.0f);
  EXPECT_FLOAT_EQ(bar.body->getAngularVelocity().z, 0.0f);

  // Positive control: cutting the free part out of the whole inverse would answer quite differently.
  const auto whole = glm::inverse(tensor) * glm::cross(arm, change);
  EXPECT_GT(std::fabs(glm::degrees(whole.y) / tick - expected), std::fabs(expected) * 0.1f);
}

TEST(RigidBodyAxisLock, ABodyLockedOnEveryAxisHasNoAngularResponse)
{
  World world(false);
  const auto body = world.box("Body", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  // Asked before the lock too, so an answer cached then is not given again.
  ASSERT_TRUE(PhysicsSystem::worldInverseInertia(*body.body, *transformOf(body.object)).has_value());
  body.body->setLockedRotation(everyAxis);

  const auto inverse = PhysicsSystem::worldInverseInertia(*body.body, *transformOf(body.object));

  ASSERT_TRUE(inverse.has_value());
  for (int column = 0; column < 3; ++column)
  {
    EXPECT_FLOAT_EQ(glm::length((*inverse)[column]), 0.0f);
  }
}

TEST(RigidBodyAxisLock, AnOverlapAlongALockedAxisIsLeftAndStaysCalm)
{
  World world;
  const auto box = sunkBox(world, 0.0f);
  box.body->setVelocity({ 0.05f, 0.0f, 0.0f });

  float fastest = 0.0f;
  for (int i = 0; i < 200; ++i)
  {
    world.step();
    fastest = std::max(fastest, glm::length(box.body->getVelocity()));
  }

  EXPECT_FLOAT_EQ(box.position().y, 0.5f);
  EXPECT_NEAR(box.position().x, 10.0f, 0.1f);
  EXPECT_LT(fastest, 0.06f);
}

TEST(RigidBodyAxisLock, AnOverlapAllButAlongALockedAxisDoesNotFlingTheBody)
{
  World world;
  const auto box = sunkBox(world, 2.0f);

  world.run(200);

  EXPECT_FLOAT_EQ(box.position().y, 0.5f);
  EXPECT_LT(std::fabs(box.position().x), 0.5f);
}

TEST(RigidBodyAxisLock, ImpulsesKeptFromBeforeALockDoNotGoOnPushing)
{
  World world;
  transformOf(world.floor)->setRotation({ 0, 0, 2 });
  const auto box = world.box("Box", { 0, 1.1f, 0 }, glm::vec3(1), 10.0f);
  box.body->setFriction(0.0f);
  world.run(5);
  ASSERT_FALSE(box.body->isFalling());

  box.body->setLockedMovement(axisLock::y);
  box.body->setLockedRotation(everyAxis);
  box.body->setVelocity(glm::vec3(0));
  const float x = box.position().x;
  world.run(2 * ticksPerSecond);

  EXPECT_NEAR(box.position().x, x, 0.05f);
}

TEST(RigidBodyAxisLock, AMoveHeldBackForTheSweepLeavesOutTheAxisLockedSince)
{
  World world(false);
  const auto box = world.box("Box", { 0, 5, 0 }, glm::vec3(0.5f), 10.0f);
  box.body->setDoGravity(false);
  box.body->setVelocity({ 1.0f, -2.0f, 0.0f });
  world.step();
  const float x = box.position().x;

  // The new velocity would meet this floor, so the step falls back to the last swept one.
  const auto floor = addObject(world.scene, "Floor", { 0, 0, 0 }, { 40, 1, 40 });
  fixtures::addBoxCollider(floor);
  box.body->setLockedMovement(axisLock::x);
  PhysicsSystem::fixedUpdate(*world.scene.objectManager, tick);

  EXPECT_FLOAT_EQ(box.position().x, x);
  EXPECT_LT(box.position().y, 2.0f);
}

TEST(RigidBodyAxisLock, ALightBodyLockedEveryWayHoldsAHeavyOne)
{
  World world(false);
  const auto anchor = world.box("Anchor", { 0, 5, 0 }, { 2.0f, 0.5f, 2.0f }, 1.0f);
  anchor.body->setLockedMovement(everyAxis);
  anchor.body->setLockedRotation(everyAxis);
  const auto heavy = world.box("Heavy", { 0.4f, 7.0f, 0.1f }, glm::vec3(0.5f), 1000.0f);

  world.run(4 * ticksPerSecond);

  EXPECT_FLOAT_EQ(anchor.position().y, 5.0f);
  EXPECT_FLOAT_EQ(anchor.position().x, 0.0f);
  EXPECT_FLOAT_EQ(glm::length(anchor.body->getVelocity()), 0.0f);
  EXPECT_NEAR(heavy.position().y, 6.0f, 0.02f);
  EXPECT_LT(glm::length(heavy.body->getVelocity()), 1e-3f);
}

TEST(RigidBodyAxisLock, AStackStandsOnABodyLockedEveryWayAsItDoesOnTheGround)
{
  const float onGround = stackHeight(false);
  EXPECT_GT(onGround, 7.0f);

  EXPECT_NEAR(stackHeight(true), onGround, 1e-3f);
}

TEST(RigidBodyAxisLock, AHingedBodySwingsFromABodyThatCannotMove)
{
  World world(false);
  const auto mount = world.box("Mount", { 0, 10, 0 }, glm::vec3(0.5f), 1.0f);
  mount.body->setLockedMovement(everyAxis);
  mount.body->setLockedRotation(everyAxis);
  const auto beam = world.box("Beam", { 3, 10, 0 }, { 1.5f, 0.2f, 0.2f }, 10.0f);
  hinge(beam, mount.object->getUUID(), { -1, 0, 0 }, { 0, 0, 1 });

  float worstGap = 0.0f;
  float lowest = 10.0f;
  for (int i = 0; i < 3 * ticksPerSecond; ++i)
  {
    world.step();
    const auto anchor = beam.position() + beam.orientation() * glm::vec3(-1.5f, 0, 0);
    worstGap = std::max(worstGap, glm::length(anchor - glm::vec3(1.5f, 10, 0)));
    lowest = std::min(lowest, beam.position().y);
  }

  EXPECT_FLOAT_EQ(mount.position().y, 10.0f);
  EXPECT_LT(worstGap, 0.05f);
  EXPECT_LT(lowest, 9.0f);
}

TEST(RigidBodyAxisLock, AHingeStillHoldsTheFreeAxesWhenALockLeavesItsPointSingular)
{
  World world(false);
  const auto body = world.box("Body", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  body.body->setLockedMovement(axisLock::y);
  hinge(body, uuids::uuid{}, glm::vec3(0), { 0, 0, 1 });
  body.body->setVelocity({ 0.1f, 0.0f, 0.1f });
  // The hinge binds where the first tick's move left the body.
  world.step();
  const auto bound = body.position();

  world.run(2 * ticksPerSecond);

  EXPECT_FLOAT_EQ(body.position().y, 10.0f);
  EXPECT_LT(glm::length(body.position() - bound), 0.05f);
}

TEST(RigidBodyAxisLock, AHingeStillHoldsItsAxisWhenALockLeavesItsAngleSingular)
{
  World world(false);
  const auto body = world.box("Body", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  body.body->setDoGravity(false);
  body.body->setLockedRotation(tipping);
  hinge(body, uuids::uuid{}, glm::vec3(0), { 1, 0, 0 });
  body.body->setAngularVelocity({ 0, 90, 0 });

  world.run(5);

  EXPECT_LT(std::fabs(body.body->getAngularVelocity().y), 1.0f);
}

TEST(RigidBodyAxisLock, AHingedBodyThatCannotTurnStaysWhereItsHingeHoldsIt)
{
  World world(false);
  const auto body = world.box("Body", { 2, 10, 0 }, { 2.0f, 0.2f, 0.2f }, 10.0f);
  body.body->setLockedRotation(everyAxis);
  hinge(body, uuids::uuid{}, { -1, 0, 0 }, { 0, 0, 1 });

  world.run(2 * ticksPerSecond);

  EXPECT_LT(glm::length(body.position() - glm::vec3(2, 10, 0)), 0.05f);
}

TEST(RigidBodyAxisLock, VelocitiesNeverHaveAPartOnALockedAxis)
{
  RigidBody body;
  body.setVelocity({ 1, 2, 3 });
  body.setAngularVelocity({ 4, 5, 6 });

  body.setLockedMovement(axisLock::y);
  body.setLockedRotation(tipping);
  EXPECT_EQ(body.getVelocity(), glm::vec3(1, 0, 3));
  EXPECT_EQ(body.getAngularVelocity(), glm::vec3(0, 5, 0));

  body.setVelocity({ 7, 8, 9 });
  body.setAngularVelocity({ 7, 8, 9 });
  EXPECT_EQ(body.getVelocity(), glm::vec3(7, 0, 9));
  EXPECT_EQ(body.getAngularVelocity(), glm::vec3(0, 8, 0));

  body.setLockedMovement(0xFF);
  body.setLockedRotation(0xF8);
  EXPECT_EQ(body.getLockedMovement(), everyAxis);
  EXPECT_EQ(body.getLockedRotation(), 0);
}

TEST(RigidBodyAxisLock, ChangingALockWakesASleeperAndAWriteToALockedAxisDoesNot)
{
  RigidBody body;
  body.setLockedMovement(axisLock::y);
  body.sleep(0, 0);

  body.setLockedMovement(axisLock::y);
  body.setVelocity({ 0, 4, 0 });
  body.setAngularVelocity({ 0, 0, 0 });
  EXPECT_TRUE(body.isAsleep());

  body.setVelocity({ 1, 4, 0 });
  EXPECT_FALSE(body.isAsleep());

  body.sleep(0, 0);
  body.setLockedRotation(axisLock::x);
  EXPECT_FALSE(body.isAsleep());
}

TEST(RigidBodyAxisLock, JsonAndTheWireCarryTheLocksAheadOfTheVelocities)
{
  RigidBody source;
  source.setLockedMovement(axisLock::y);
  source.setLockedRotation(tipping);
  source.setVelocity({ 1, 0, 3 });
  EXPECT_EQ(source.serialize().at("lockedMovement"), nlohmann::json({ false, true, false }));

  // The targets hold other locks, which must not filter the incoming velocity.
  RigidBody loaded;
  loaded.setLockedMovement(axisLock::x);
  loaded.loadFromJSON(source.serialize());

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());
  RigidBody unpacked;
  unpacked.setLockedMovement(axisLock::x);
  unpacked.unpack(reader);
  EXPECT_EQ(reader.remaining(), 0u);

  for (const RigidBody* target : { &loaded, &unpacked })
  {
    EXPECT_EQ(target->getLockedMovement(), axisLock::y);
    EXPECT_EQ(target->getLockedRotation(), tipping);
    EXPECT_EQ(target->getVelocity(), glm::vec3(1, 0, 3));
  }
}

TEST(RigidBodyAxisLock, AbsentAndMalformedKeysKeepTheHeldLocks)
{
  RigidBody fresh;
  fresh.loadFromJSON(withoutLocks(fresh.serialize()));
  EXPECT_EQ(fresh.getLockedMovement(), 0);
  EXPECT_EQ(fresh.getLockedRotation(), 0);

  RigidBody held;
  held.setLockedMovement(axisLock::z);
  held.loadFromJSON(withoutLocks(held.serialize()));
  EXPECT_EQ(held.getLockedMovement(), axisLock::z);

  for (const auto& bad : { nlohmann::json(7), nlohmann::json({ true, true }), nlohmann::json({ true, 1, false }) })
  {
    auto data = held.serialize();
    data["lockedMovement"] = bad;
    held.loadFromJSON(data);
    EXPECT_EQ(held.getLockedMovement(), axisLock::z) << bad.dump();
  }
}

TEST(RigidBodyAxisLock, UnpackRefusesBitsOutsideTheThreeAxes)
{
  RigidBody source;
  net::Message packed(net::MessageType::undefined);
  source.pack(packed);
  net::MessageReader fields(packed);
  static_cast<void>(fields.read<ComponentType>());

  for (const bool rotation : { false, true })
  {
    net::Message message(net::MessageType::undefined);
    message.write(glm::vec3(0));
    message.write(0.5f);
    message.write(true);
    message.write(-9.81f);
    message.write(glm::vec3(0));
    message.write(10.0f);
    message.write(0.0f);
    message.write(0.5f);
    message.write(static_cast<std::uint8_t>(rotation ? 0 : 8));
    message.write(static_cast<std::uint8_t>(rotation ? 8 : 0));
    message.write(glm::vec3(0));
    message.write(false);
    net::MessageReader reader(message);

    RigidBody target;
    EXPECT_THROW(target.unpack(reader), RefusedPayload) << rotation;
  }
}

TEST(RigidBodyAxisLock, ScriptsReadAndWriteTheLocksAndOnlyAChangeIsReplicated)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Scripted", { 0, 0, 0 });
  const auto body = fixtures::addRigidBody(object);
  const auto uuid = uuids::to_string(object->getUUID());

  BindingContext::setObjectManager(scene.objectManager.get());
  static_cast<void>(BindingContext::takeComponentEdits());
  const auto bindings = RigidBodyBindingsProvider::getBindings();

  bindings.setLockedMovement(uuid.c_str(), 0);
  bindings.setLockedRotation(uuid.c_str(), 8);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  bindings.setLockedMovement(uuid.c_str(), axisLock::y);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  bindings.setLockedRotation(uuid.c_str(), tipping);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  EXPECT_EQ(body->getLockedMovement(), axisLock::y);
  EXPECT_EQ(bindings.getLockedMovement(uuid.c_str()), axisLock::y);
  EXPECT_EQ(bindings.getLockedRotation(uuid.c_str()), tipping);
  EXPECT_EQ(bindings.getLockedRotation("not-a-uuid"), 0);

  BindingContext::setObjectManager(nullptr);
}

namespace {
  // A yaw-only panel at startYaw, spinning at 90 degrees a second on a vertical hinge at local x = hingeAt, with
  // the velocity that spin gives its center. connected nil hinges it to the world.
  Part spinningPanel(World& world, const float startYaw, const float hingeAt, const uuids::uuid& connected,
                     const std::uint8_t lockedRotation)
  {
    auto panel = world.box("Panel", { 0, 5, 0 }, { 1.0f, 1.0f, 0.1f }, 10.0f);
    panel.body->setDoGravity(false);
    panel.body->setAngularDamping(0.0f);
    panel.body->setLockedRotation(lockedRotation);
    transformOf(panel.object)->setRotation({ 0, startYaw, 0 });
    hinge(panel, connected, { hingeAt, 0, 0 }, { 0, 1, 0 });

    const glm::vec3 arm = panel.orientation() * glm::vec3(hingeAt, 0, 0);
    panel.body->setAngularVelocity({ 0, 90, 0 });
    panel.body->setVelocity(glm::cross(glm::vec3(0, glm::radians(90.0f), 0), -arm) * tick);

    return panel;
  }

  // The slowest and fastest yaw rates over six seconds, a turn and a half.
  struct SpinRange {
    float slowest = 90.0f;
    float fastest = 90.0f;
  };

  SpinRange spinPanel(const float startYaw, const float hingeAt, const bool toBody,
                      const std::uint8_t lockedRotation = tipping)
  {
    World world(false);
    uuids::uuid connected;
    if (toBody)
    {
      const auto post = world.box("Post", { 0, 1, 0 }, glm::vec3(0.2f), 10.0f);
      post.body->setLockedMovement(everyAxis);
      post.body->setLockedRotation(everyAxis);
      connected = post.object->getUUID();
    }
    const auto panel = spinningPanel(world, startYaw, hingeAt, connected, lockedRotation);

    SpinRange range;
    for (int i = 0; i < 6 * ticksPerSecond; ++i)
    {
      world.step();
      range.slowest = std::min(range.slowest, panel.body->getAngularVelocity().y);
      range.fastest = std::max(range.fastest, panel.body->getAngularVelocity().y);
    }

    return range;
  }

  struct Collision {
    float energyBefore = 0.0f;
    float energyAfter = 0.0f;
    // What the pair's momentum along y and z moved by, over the momentum brought in.
    float momentumError = 0.0f;
    float separating = 0.0f;
  };

  // A ball of massB moving along x strikes a 1 kg ball locked along x. The line between them leans towardZ away
  // from x, so that much of the locked ball's answer is free.
  Collision strikeLockedBall(const float massB, const float towardZ, const float friction)
  {
    World world(false);
    const glm::vec3 normal(std::sqrt(1.0f - towardZ * towardZ), 0.0f, towardZ);
    const glm::vec3 velocity(0.2f, 0.0f, 0.0f);
    const auto locked = world.wheel("Locked", { 0, 10, 0 }, 1.0f);
    const auto striker = world.wheel("Striker", glm::vec3(0, 10, 0) - normal * 0.999f - velocity, massB);
    for (const auto* part : { &locked, &striker })
    {
      part->body->setDoGravity(false);
      part->body->setAngularDamping(0.0f);
      part->body->setFriction(friction);
    }
    locked.body->setLockedMovement(axisLock::x);
    striker.body->setVelocity(velocity);
    world.step();

    const auto energyOf = [](const Part& part)
    {
      const auto spin = glm::radians(part.body->getAngularVelocity()) * tick;
      const float linear = glm::dot(part.body->getVelocity(), part.body->getVelocity());
      // A solid sphere's inertia is 0.4 m r^2.
      return 0.5f * part.body->getMass() * (linear + 0.4f * wheelRadius * wheelRadius * glm::dot(spin, spin));
    };

    const auto a = locked.body->getVelocity();
    const auto b = striker.body->getVelocity();
    const auto momentum = a + massB * b;

    return { 0.5f * massB * glm::dot(velocity, velocity), energyOf(locked) + energyOf(striker),
             glm::length(glm::vec2(momentum.y, momentum.z)) / (massB * velocity.x), glm::dot(a - b, normal) };
  }
}

TEST(RigidBodyAxisLock, AHingedPanelLockedUprightKeepsSpinningFromAnyYaw)
{
  // About its own middle, and as a door about an edge, which the hinge's drift correction slows a little whether or
  // not it is locked.
  for (const float hingeAt : { 0.0f, -1.0f })
  {
    const auto unlocked = spinPanel(0.0f, hingeAt, false, 0);
    EXPECT_GT(unlocked.slowest, hingeAt == 0.0f ? 89.0f : 75.0f);
    for (const float yaw : { 0.0f, 45.0f, 89.0f, 135.0f, 180.0f, 270.0f })
    {
      for (const bool toBody : { false, true })
      {
        const auto range = spinPanel(yaw, hingeAt, toBody);
        EXPECT_NEAR(range.slowest, unlocked.slowest, 1.0f) << yaw << " " << toBody << " " << hingeAt;
        EXPECT_NEAR(range.fastest, unlocked.fastest, 1.0f) << yaw << " " << toBody << " " << hingeAt;
      }
    }
  }
}

TEST(RigidBodyAxisLock, AStrikeAlmostAlongALockedAxisKeepsEnergyAndTheFreeMomentum)
{
  for (const float massB : { 1.0f, 10.0f, 200.0f, 1000.0f })
  {
    for (const float towardZ : { 0.02f, 0.085f, 0.099f, 0.101f, 0.3f })
    {
      const auto slick = strikeLockedBall(massB, towardZ, 0.0f);
      EXPECT_NEAR(slick.energyAfter, slick.energyBefore, 0.01f * slick.energyBefore) << massB << " " << towardZ;
      EXPECT_LT(slick.momentumError, 1e-3f) << massB << " " << towardZ;
      EXPECT_GT(slick.separating, -1e-3f) << massB << " " << towardZ;

      const auto rough = strikeLockedBall(massB, towardZ, 0.5f);
      EXPECT_LT(rough.energyAfter, 1.001f * rough.energyBefore) << massB << " " << towardZ;
      EXPECT_LT(rough.momentumError, 1e-3f) << massB << " " << towardZ;
    }
  }
}

TEST(RigidBodyAxisLock, AHeavyBallDoesNotPassThroughAPinnedOneHitAboutItsCenter)
{
  for (const float offCenter : { 0.0f, 0.02f })
  {
    World world(false);
    const auto pinned = world.wheel("Pinned", { 0, 10, 0 }, 1.0f);
    pinned.body->setLockedMovement(everyAxis);
    pinned.body->setDoGravity(false);
    const auto striker = world.wheel("Striker", { -2, 10, offCenter }, 200.0f);
    striker.body->setDoGravity(false);
    striker.body->setVelocity({ 0.2f, 0, 0 });

    world.run(ticksPerSecond);

    EXPECT_LT(striker.position().x, -0.9f) << offCenter;
    EXPECT_LE(striker.body->getVelocity().x, 0.0f) << offCenter;
    EXPECT_EQ(pinned.position(), glm::vec3(0, 10, 0)) << offCenter;
  }
}

TEST(RigidBodyAxisLock, APinnedWheelHingedAHairOffItsCenterKeepsItsSpin)
{
  World world(false);
  const auto wheel = world.wheel("Wheel", { 0, 10, 0 }, 1.0f);
  wheel.body->setDoGravity(false);
  wheel.body->setAngularDamping(0.0f);
  wheel.body->setLockedMovement(everyAxis);
  hinge(wheel, {}, { 1e-7f, 0, 0 }, { 0, 1, 0 });
  wheel.body->setAngularVelocity({ 0, 90, 0 });

  world.run(ticksPerSecond);

  EXPECT_NEAR(wheel.body->getAngularVelocity().y, 90.0f, 1.0f);
}
