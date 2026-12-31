#include <gtest/gtest.h>

#include "TestScene.h"
#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "PhysicsTestHelpers.h"
#include "WireTypes.h"

#include <Protocol.h>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace physicsFixtures;
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::transformOf;
}

TEST(PhysicsIntegration, GravityAccumulatesInVelocityAndAddsUpInDistance)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Falling", { 0, 0, 0 });
  const auto body = addBody(object, true);

  ASSERT_FLOAT_EQ(body->getGravity(), defaultGravity);
  ASSERT_FLOAT_EQ(body->getMass(), defaultMass);

  for (int tick = 0; tick < 3; ++tick)
  {
    PhysicsSystem::fixedUpdate(*scene.objectManager, dt);
  }

  // Velocity gains the same amount every tick, and the position gains the running total of the ticks before:
  // a tick moves the body by the velocity it began with and only then adds gravity, which the contact solver
  // gets to answer before it moves anything. So after three ticks the body has moved 0+1+2 tick-steps.
  EXPECT_NEAR(body->getVelocity().y, 3.0f * gravityPerTick, 1e-5f);
  EXPECT_NEAR(transformOf(object)->getPosition().y, 3.0f * gravityPerTick, 1e-5f);
}

namespace {
  // How far a body dropped from rest falls in one simulated second of ticks of the given length.
  float fallInOneSecond(const float tickLength)
  {
    const auto scene = makeScene();
    const auto object = addObject(scene, "Dropped", { 0, 0, 0 });
    addBody(object, true);

    const int ticks = static_cast<int>(std::lround(1.0f / tickLength));
    for (int tick = 0; tick < ticks; ++tick)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tickLength);
    }

    return -transformOf(object)->getPosition().y;
  }
}

TEST(PhysicsIntegration, AFallCoversTheSameDistanceWhateverTheTickLength)
{
  // Closed form for a drop from rest: g t^2 / 2, in world units. Moving by the velocity each tick began with falls
  // short of it by the share dt of that distance, so the tolerance is that shortfall and not a loose guess.
  constexpr float expected = 0.5f * 9.81f * PhysicsSystem::unitsPerMeter;
  constexpr float coarse = 0.1f;
  constexpr float fine = 1.0f / 50.0f;

  const float coarseFall = fallInOneSecond(coarse);
  const float fineFall = fallInOneSecond(fine);

  EXPECT_NEAR(coarseFall, expected * (1.0f - coarse), 1e-2f);
  EXPECT_NEAR(fineFall, expected * (1.0f - fine), 1e-2f);
  EXPECT_NEAR(fineFall, coarseFall, expected * (coarse - fine) + 1e-2f);
}

TEST(PhysicsIntegration, AFallAtTheServerTickMatchesTheGravityOfFiveUnitsToTheMeter)
{
  // The world is five units to the meter, so the default gravity is 49.05 units a second squared.
  constexpr float serverTick = 1.0f / 50.0f;
  constexpr float authoredAcceleration = 49.05f;

  const float fall = fallInOneSecond(serverTick);

  EXPECT_NEAR(fall, 0.5f * authoredAcceleration * (1.0f - serverTick), 1e-2f);
}

TEST(PhysicsIntegration, GravityInMetersPerSecondSquaredAcceleratesAtUnitsPerMeterWorldUnitsAtAnyTick)
{
  for (const float tickLength : { 0.1f, 1.0f / 50.0f })
  {
    const auto scene = makeScene();
    const auto object = addObject(scene, "Dropped", { 0, 0, 0 });
    const auto body = addBody(object, true);
    body->setGravity(-9.81f);

    constexpr int ticks = 5;
    for (int tick = 0; tick < ticks; ++tick)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tickLength);
    }

    const float acceleration = -body->getVelocity().y / (static_cast<float>(ticks) * tickLength * tickLength);
    EXPECT_NEAR(acceleration, 9.81f * PhysicsSystem::unitsPerMeter, 1e-2f) << "tick " << tickLength;
  }
}

TEST(PhysicsIntegration, ABodyWithGravityOffDoesNotMoveOnItsOwn)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Static", { 1, 2, 3 });
  const auto body = addBody(object, false);

  for (int tick = 0; tick < 10; ++tick)
  {
    PhysicsSystem::fixedUpdate(*scene.objectManager, dt);
  }

  expectNear("position", transformOf(object)->getPosition(), { 1, 2, 3 });

  // Turned back on, so the stillness above is the flag rather than an integrator that has stopped
  // running - which is what an assertion that only checks nothing happened would otherwise allow.
  body->setDoGravity(true);
  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);
  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

  EXPECT_NEAR(transformOf(object)->getPosition().y, 2.0f + gravityPerTick, 1e-5f);
}

TEST(PhysicsIntegration, ABodyInFlightKeepsItsHorizontalSpeed)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Thrown", { 0, 0, 0 });
  const auto body = addBody(object, true);

  body->setVelocity({ 1, 0, 1 });

  for (int tick = 0; tick < 10; ++tick)
  {
    PhysicsSystem::fixedUpdate(*scene.objectManager, dt);
  }

  // Friction acts where a body touches something. It used to damp every body's horizontal velocity every
  // tick, so anything thrown drifted to a halt in mid-air.
  EXPECT_FLOAT_EQ(body->getVelocity().x, 1.0f);
  EXPECT_FLOAT_EQ(body->getVelocity().z, 1.0f);
  EXPECT_NEAR(body->getVelocity().y, 10.0f * gravityPerTick, 1e-5f);
}

TEST(PhysicsIntegration, AQueuedForceIsAppliedOnceAndThenForgotten)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Pushed", { 0, 0, 0 });
  const auto body = addBody(object, false);

  constexpr float change = 5.0f * PhysicsSystem::unitsPerMeter * dt;
  body->addPendingForce({ 0, 5, 0 }, transformOf(object)->getPosition(), ForceMode::velocityChange);

  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

  // The force changes the velocity this tick and moves the body from the next, once the contacts have seen it.
  EXPECT_NEAR(body->getVelocity().y, change, 1e-5f);
  EXPECT_NEAR(transformOf(object)->getPosition().y, 0.0f, 1e-5f);

  // A script queues a force for the tick, not forever. Draining is what stops one jump input from
  // accelerating the body every tick after it.
  EXPECT_TRUE(body->getPendingForces().empty());

  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);
  PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

  EXPECT_NEAR(body->getVelocity().y, change, 1e-5f);
  EXPECT_NEAR(transformOf(object)->getPosition().y, 2.0f * change, 1e-5f);
}

TEST(PhysicsIntegration, AQueuedForceChangesTheVelocityByItsMode)
{
  const auto velocityAfter = [](const ForceMode mode, const float mass)
  {
    const auto scene = makeScene();
    const auto object = addObject(scene, "Pushed", { 0, 0, 0 });
    const auto body = addBody(object, false);

    body->setMass(mass);
    body->addPendingForce({ 4, 0, 0 }, transformOf(object)->getPosition(), mode);
    PhysicsSystem::fixedUpdate(*scene.objectManager, dt);

    return body->getVelocity().x;
  };

  // Acting for the tick, a force and an acceleration are scaled the way gravity is; a force and an
  // impulse are divided by the mass. An impulse and a velocity change are meters per second, scaled by one dt.
  constexpr float perTick = PhysicsSystem::unitsPerMeter * dt * dt;
  constexpr float perTickSpeed = PhysicsSystem::unitsPerMeter * dt;
  EXPECT_NEAR(velocityAfter(ForceMode::force, 2.0f), 4.0f * perTick / 2.0f, 1e-6f);
  EXPECT_NEAR(velocityAfter(ForceMode::acceleration, 2.0f), 4.0f * perTick, 1e-6f);
  EXPECT_NEAR(velocityAfter(ForceMode::impulse, 2.0f), 4.0f * perTickSpeed / 2.0f, 1e-6f);
  EXPECT_NEAR(velocityAfter(ForceMode::velocityChange, 2.0f), 4.0f * perTickSpeed, 1e-6f);

  // The same impulse moves a body of twice the mass half as fast, and so half as far; a velocity change
  // moves both alike.
  EXPECT_NEAR(velocityAfter(ForceMode::impulse, 4.0f), velocityAfter(ForceMode::impulse, 2.0f) / 2.0f, 1e-6f);
  EXPECT_NEAR(velocityAfter(ForceMode::velocityChange, 4.0f), velocityAfter(ForceMode::velocityChange, 2.0f), 1e-6f);
}

namespace {
  constexpr float serverTick = 1.0f / 50.0f;

  // Queues the same push every tick for one simulated second of ticks of the given length and returns the body's
  // final height. The body has gravity and no floor.
  float heightAfterOneSecond(const float tickLength, const ForceMode mode, const glm::vec3& push, const float mass)
  {
    const auto scene = makeScene();
    const auto object = addObject(scene, "Pushed", { 0, 0, 0 });
    const auto body = addBody(object, true);
    body->setMass(mass);

    const int ticks = static_cast<int>(std::lround(1.0f / tickLength));
    for (int tick = 0; tick < ticks; ++tick)
    {
      body->addPendingForce(push, transformOf(object)->getPosition(), mode);
      PhysicsSystem::fixedUpdate(*scene.objectManager, tickLength);
    }

    return transformOf(object)->getPosition().y;
  }
}

TEST(PhysicsIntegration, AnAccelerationOfMinusGravityHoldsABodyUpAtAnyTickLength)
{
  for (const float tickLength : { 0.1f, serverTick })
  {
    EXPECT_NEAR(heightAfterOneSecond(tickLength, ForceMode::acceleration, { 0, 9.81f, 0 }, defaultMass), 0.0f, 1e-4f)
      << "tick " << tickLength;
  }
}

// Pushes a free body (no gravity) once and returns how far it moves along x in the second after the push tick. A tick
// moves a body by the velocity it began with, so the push tick itself covers no distance.
namespace {
  float distanceAfterOneSecond(const float tickLength, const ForceMode mode, const float push, const float mass)
  {
    const auto scene = makeScene();
    const auto object = addObject(scene, "Pushed", { 0, 0, 0 });
    const auto body = addBody(object, false);
    body->setMass(mass);
    body->setGravity(0.0f);

    body->addPendingForce({ push, 0, 0 }, transformOf(object)->getPosition(), mode);
    const int ticks = static_cast<int>(std::lround(1.0f / tickLength)) + 1;
    for (int tick = 0; tick < ticks; ++tick)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tickLength);
    }

    return transformOf(object)->getPosition().x;
  }
}

TEST(PhysicsIntegration, AVelocityChangeAndAnImpulseMoveABodyTheSameDistanceAtAnyTickLength)
{
  for (const float tickLength : { 0.1f, serverTick })
  {
    const float byChange = distanceAfterOneSecond(tickLength, ForceMode::velocityChange, 2.0f, 4.0f);
    const float byImpulse = distanceAfterOneSecond(tickLength, ForceMode::impulse, 8.0f, 4.0f);

    EXPECT_NEAR(byImpulse, byChange, 1e-3f) << "tick " << tickLength;
    EXPECT_GT(byChange, 1.0f) << "tick " << tickLength;
  }

  EXPECT_NEAR(distanceAfterOneSecond(0.1f, ForceMode::velocityChange, 2.0f, 4.0f),
              distanceAfterOneSecond(serverTick, ForceMode::velocityChange, 2.0f, 4.0f), 1e-2f);
  EXPECT_NEAR(distanceAfterOneSecond(0.1f, ForceMode::impulse, 8.0f, 4.0f),
              distanceAfterOneSecond(serverTick, ForceMode::impulse, 8.0f, 4.0f), 1e-2f);
}

TEST(PhysicsIntegration, AVelocityChangeInMetersPerSecondMovesAFreeBodyThatManyMetersEachSecond)
{
  for (const float tickLength : { 0.1f, serverTick })
  {
    const float distance = distanceAfterOneSecond(tickLength, ForceMode::velocityChange, 3.0f, 1.0f);

    EXPECT_NEAR(distance, 3.0f * PhysicsSystem::unitsPerMeter, 1e-3f) << "tick " << tickLength;
  }
}

TEST(PhysicsIntegration, AForceActsAsItsAccelerationAtAnyTickLength)
{
  for (const float tickLength : { 0.1f, serverTick })
  {
    const float byAcceleration = heightAfterOneSecond(tickLength, ForceMode::acceleration, { 0, 3.0f, 0 }, 4.0f);
    const float byForce = heightAfterOneSecond(tickLength, ForceMode::force, { 0, 12.0f, 0 }, 4.0f);

    EXPECT_NEAR(byForce, byAcceleration, 1e-4f) << "tick " << tickLength;
    EXPECT_GT(std::fabs(byForce), 1.0f) << "tick " << tickLength;
  }
}

TEST(PhysicsIntegration, ASustainedAccelerationMovesABodyTheSameDistanceAtAnyTickLength)
{
  // The push of 5 adds to gravity's -9.81, so the net is the closed form 0.5 * a * t^2 over one second, short by
  // the tick's share of it because a tick moves by the velocity it began with.
  constexpr float net = (5.0f - 9.81f) * PhysicsSystem::unitsPerMeter;
  for (const float tickLength : { 0.1f, serverTick })
  {
    const float height = heightAfterOneSecond(tickLength, ForceMode::acceleration, { 0, 5.0f, 0 }, defaultMass);

    EXPECT_NEAR(height, 0.5f * net, std::fabs(0.5f * net) * (tickLength + 0.01f)) << "tick " << tickLength;
  }
}

TEST(PhysicsIntegration, AForceThroughTheCentreOfMassDoesNotSpinTheBody)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Pushed", { 0, 0, 0 });
  const auto body = addBody(object, false);

  const auto transform = transformOf(object);
  PhysicsSystem::applyVelocityChange(*body, *transform, { 1, 0, 0 }, transform->getPosition(), dt);

  expectNear("velocity", body->getVelocity(), { 1, 0, 0 });
  expectNear("angular velocity", body->getAngularVelocity(), { 0, 0, 0 });
}

TEST(PhysicsIntegration, AForceAlmostThroughTheCentreIsTreatedAsThroughIt)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Pushed", { 0, 0, 0 });
  const auto body = addBody(object, false);

  const auto transform = transformOf(object);

  // Five thousandths off centre, inside the one-centimetre lever arm applyVelocityChange refuses to divide by.
  // The exactly-centred case above proves nothing about that guard - the cross product of a zero vector
  // is zero whether the guard is there or not - so this is the one that would notice it going away.
  PhysicsSystem::applyVelocityChange(*body, *transform, { 1, 0, 0 }, { 0, 0.005f, 0 }, dt);

  expectNear("velocity", body->getVelocity(), { 1, 0, 0 });
  expectNear("angular velocity", body->getAngularVelocity(), { 0, 0, 0 });
}

TEST(PhysicsIntegration, AForceOffTheCentreSpinsTheBodyThroughItsInertiaTensor)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Pushed", { 0, 0, 0 });
  const auto body = addBody(object, false);

  const auto transform = transformOf(object);

  // Pushed along +x one unit above the centre: r x F = (0,1,0) x (1,0,0) = (0,0,-1), through the inverse of
  // the inertia tensor. The push is a change of velocity, so the tensor is per unit mass. A unit-scale box
  // reaches one unit from its centre on every axis, so each diagonal is (1 + 1) / 3 and its inverse 1.5.
  PhysicsSystem::applyVelocityChange(*body, *transform, { 1, 0, 0 }, { 0, 1, 0 }, dt);

  expectNear("spin per tick", spinPerTickOf(*body), { 0, 0, -1.5f });
}

TEST(PhysicsIntegration, AVelocityChangeMovesAndTurnsABodyAlikeWhateverItsMass)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Heavy", { 0, 0, 0 });
  const auto body = addBody(object, false);

  body->setMass(20.0f);

  const auto transform = transformOf(object);
  PhysicsSystem::applyVelocityChange(*body, *transform, { 1, 0, 0 }, { 0, 1, 0 }, dt);

  // Scaling only the spin by the mass would have a contact resolve a heavy body's tipping into more fall and
  // less turn than it allows.
  expectNear("velocity", body->getVelocity(), { 1, 0, 0 });
  expectNear("spin per tick", spinPerTickOf(*body), { 0, 0, -1.5f });
}

TEST(PhysicsIntegration, AnImpulseMovesAndTurnsABodyOfTwiceTheMassHalfAsFar)
{
  const auto scene = makeScene();
  const auto light = addObject(scene, "Light", { 0, 0, 0 });
  const auto lightBody = addBody(light, false);
  const auto heavy = addObject(scene, "Heavy", { 0, 0, 0 });
  const auto heavyBody = addBody(heavy, false);

  lightBody->setMass(10.0f);
  heavyBody->setMass(20.0f);

  PhysicsSystem::applyImpulse(*lightBody, *transformOf(light), { 10, 0, 0 }, { 0, 1, 0 }, dt);
  PhysicsSystem::applyImpulse(*heavyBody, *transformOf(heavy), { 10, 0, 0 }, { 0, 1, 0 }, dt);

  // The light body gets the unit change of velocity the tests above give it directly.
  expectNear("light velocity", lightBody->getVelocity(), { 1, 0, 0 });
  expectNear("light spin per tick", spinPerTickOf(*lightBody), { 0, 0, -1.5f });

  expectNear("heavy velocity", heavyBody->getVelocity(), { 0.5f, 0, 0 });
  expectNear("heavy spin per tick", spinPerTickOf(*heavyBody), { 0, 0, -0.75f });
}

TEST(PhysicsIntegration, AWiderBodyIsHarderToSpinAboutItsShortAxis)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Wide", { 0, 0, 0 });
  const auto body = addBody(object, false);

  const auto transform = transformOf(object);
  transform->setScale({ 3, 1, 1 });
  PhysicsSystem::applyVelocityChange(*body, *transform, { 1, 0, 0 }, { 0, 1, 0 }, dt);

  // Izz takes width and height: (9 + 1) / 3, so the same push spins it at 0.3 rather than 1.5. The tensor
  // has to see the object's scale.
  expectNear("spin per tick", spinPerTickOf(*body), { 0, 0, -0.3f });
}

TEST(PhysicsIntegration, ATurnedBodySpinsThroughTheInertiaOfTheAxisNowLyingAlongTheTorque)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Turned", { 0, 0, 0 });
  const auto body = addBody(object, false);

  const auto transform = transformOf(object);
  transform->setScale({ 3, 1, 1 });
  transform->setRotation({ 0, 90, 0 });

  // The same push as above, but the long axis is turned from world x onto world z, the axis the torque
  // (0,0,-1) is about. The body now turns about one of its short axes, whose inertia is (1 + 1) / 3, so it
  // spins at 1.5 - not the 0.3 of its long axis, which is what applying the body-frame tensor to a
  // world-space torque gives.
  PhysicsSystem::applyVelocityChange(*body, *transform, { 1, 0, 0 }, { 0, 1, 0 }, dt);

  expectNear("spin per tick", spinPerTickOf(*body), { 0, 0, -1.5f });
}

TEST(PhysicsIntegration, ADegenerateScaleKeepsAngularVelocityFiniteInsteadOfSpinningToNaN)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Flattened", { 0, 0, 0 }, { 0, 0, 0 });
  const auto body = addBody(object, false);

  const auto transform = transformOf(object);

  // Every diagonal of the inertia tensor collapses to zero at this scale, so inverting it (the pre-fix
  // behaviour) produces inf, and inf times the zero cross product below is NaN. The off-centre push below
  // must be skipped rather than turned into a spin that never recovers.
  PhysicsSystem::applyVelocityChange(*body, *transform, { 1, 0, 0 }, { 0, 1, 0 }, dt);

  const auto angularVelocity = body->getAngularVelocity();
  EXPECT_TRUE(std::isfinite(angularVelocity.x));
  EXPECT_TRUE(std::isfinite(angularVelocity.y));
  EXPECT_TRUE(std::isfinite(angularVelocity.z));

  // Positive control: a normal body at the same lever arm does pick up spin, so the assertion above is
  // catching the degenerate tensor rather than a guard that swallows every off-centre push.
  const auto normalObject = addObject(scene, "Normal", { 0, 0, 0 });
  const auto normalBody = addBody(normalObject, false);
  PhysicsSystem::applyVelocityChange(*normalBody, *transformOf(normalObject), { 1, 0, 0 }, { 0, 1, 0 }, dt);

  expectNear("spin per tick", spinPerTickOf(*normalBody), { 0, 0, -1.5f });
}

TEST(PhysicsIntegration, SetMassRefusesToLeaveTheBodyAtZeroOrNegativeMass)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "MassSetting", { 0, 0, 0 });
  const auto body = addBody(object, false);

  body->setMass(0.0f);
  EXPECT_TRUE(std::isfinite(body->getMass()));
  EXPECT_GT(body->getMass(), 0.0f);

  body->setMass(-5.0f);
  EXPECT_TRUE(std::isfinite(body->getMass()));
  EXPECT_GT(body->getMass(), 0.0f);

  // Positive control: an ordinary positive mass is kept as given, not silently floored too.
  body->setMass(20.0f);
  EXPECT_FLOAT_EQ(body->getMass(), 20.0f);
}

namespace {
  // Pins the floor RigidBody.cpp applies (kMinMass), which is not exposed.
  constexpr float minimumMass = 0.001f;

  nlohmann::json rigidBodyJsonWithMass(const float mass)
  {
    return {
      { "type", "RigidBody" },
      { "velocity", { 0, 0, 0 } },
      { "angularVelocity", { 0, 0, 0 } },
      { "friction", 0.5f },
      { "doGravity", true },
      { "gravity", -9.81f },
      { "mass", mass }
    };
  }

  float massAfterUnpacking(const float mass)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::rigidBody);
    message.write(glm::vec3(0.0f));
    message.write(0.5f);
    message.write(true);
    message.write(-9.81f);
    message.write(glm::vec3(0.0f));
    message.write(mass);

    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());

    RigidBody body;
    body.unpack(reader);

    return body.getMass();
  }
}

TEST(PhysicsIntegration, SetMassKeepsAMassAtTheFloorAndRaisesOneJustUnderIt)
{
  RigidBody body;

  body.setMass(minimumMass);
  EXPECT_FLOAT_EQ(body.getMass(), minimumMass);

  body.setMass(minimumMass * 0.9f);
  EXPECT_FLOAT_EQ(body.getMass(), minimumMass);
}

TEST(PhysicsIntegration, LoadingABodyFromJsonFloorsAMassOfZeroOrLess)
{
  RigidBody body;

  body.loadFromJSON(rigidBodyJsonWithMass(0.0f));
  EXPECT_FLOAT_EQ(body.getMass(), minimumMass);

  body.loadFromJSON(rigidBodyJsonWithMass(-5.0f));
  EXPECT_FLOAT_EQ(body.getMass(), minimumMass);

  // Positive control: an ordinary mass loads as given.
  body.loadFromJSON(rigidBodyJsonWithMass(12.5f));
  EXPECT_FLOAT_EQ(body.getMass(), 12.5f);
}

TEST(PhysicsIntegration, UnpackingABodyFloorsAMassOfZeroOrLess)
{
  EXPECT_FLOAT_EQ(massAfterUnpacking(0.0f), minimumMass);
  EXPECT_FLOAT_EQ(massAfterUnpacking(-5.0f), minimumMass);

  // Positive control: an ordinary mass unpacks as given.
  EXPECT_FLOAT_EQ(massAfterUnpacking(12.5f), 12.5f);
}

namespace {
  // The share of its spin a free body keeps after the given number of ticks of the given length.
  float spinKept(const float tickLength, const int ticks)
  {
    const auto scene = makeScene();
    const auto object = addObject(scene, "Spinning", { 0, 0, 0 });
    const auto body = addBody(object, false);
    constexpr float startSpeed = 90.0f;
    body->setAngularVelocity({ 0, startSpeed, 0 });

    for (int tick = 0; tick < ticks; ++tick)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tickLength);
    }

    return glm::length(body->getAngularVelocity()) / startSpeed;
  }
}

TEST(PhysicsIntegration, SpinDecaysByTheSameShareEachSecondWhateverTheTickLength)
{
  const float retention = std::pow(PhysicsSystem::referenceDamping, 1.0f / PhysicsSystem::referenceStep);

  const float coarse = spinKept(0.1f, 10);
  const float fine = spinKept(PhysicsSystem::referenceStep, 50);

  EXPECT_NEAR(coarse, retention, retention * 1e-3f);
  EXPECT_NEAR(fine, retention, retention * 1e-3f);
  EXPECT_NEAR(coarse, fine, fine * 1e-3f);
  // Positive control: the spin did decay, so the matches above are not a body that never lost any.
  EXPECT_LT(fine, 0.7f);
  EXPECT_GT(fine, 0.5f);
}

TEST(PhysicsIntegration, ATickAtTheServerStepScalesSpinByTheReferenceDamping)
{
  const float kept = spinKept(PhysicsSystem::referenceStep, 1);

  EXPECT_EQ(kept, 90.0f * PhysicsSystem::referenceDamping / 90.0f);
  EXPECT_LT(kept, 1.0f);
}

namespace {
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
