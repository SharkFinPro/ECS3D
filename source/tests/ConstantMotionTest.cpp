#include <gtest/gtest.h>

#include "DeltaWire.h"
#include "StateDeltaStream.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/ConstantMotionPose.h"
#include "objects/ConstantMotionRunner.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ConstantMotion.h"
#include "objects/components/RotationConvention.h"
#include "objects/components/Transform.h"

#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <memory>
#include <set>
#include <string>

namespace {
  using fixtures::expectNear;
  using fixtures::transformOf;

  constexpr float tickSeconds = 1.0f / 60.0f;

  void expectSameTurn(const glm::vec3& actual, const glm::quat& expected)
  {
    EXPECT_NEAR(std::abs(glm::dot(eulerDegreesToQuat(actual), expected)), 1.0f, 1e-6f);
  }

  // A started scene with one object moving a unit and turning a degree and a half each tick.
  struct Server {
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<Object> mover = fixtures::addObject(scene, "Mover");
    std::shared_ptr<ConstantMotion> motion = std::make_shared<ConstantMotion>();
    ConstantMotionRunner runner;
    uint64_t tick = 0;

    Server()
    {
      motion->setSpin({ 0, 90, 0 });
      motion->setVelocity({ 60, 0, 0 });
      mover->addComponent(motion);
      scene.objectManager->start();
    }

    void run(const uint64_t until)
    {
      while (tick < until)
      {
        runner.step(*scene.objectManager, ++tick, tickSeconds);
        static_cast<void>(runner.sync(*scene.objectManager, tick));
      }
    }

    [[nodiscard]] float x() const
    {
      return transformOf(mover)->getLocalPosition().x;
    }

    void expectTurnedTicks(const double ticks) const
    {
      const auto angle = glm::radians(static_cast<float>(std::fmod(1.5 * ticks, 360.0)));
      expectSameTurn(transformOf(mover)->getLocalRotation(), glm::angleAxis(angle, glm::vec3(0, 1, 0)));
    }
  };
}

TEST(ConstantMotionPose, StaysExactAfterADayOfServerTime)
{
  const MotionPose base{ { 1, 2, 3 }, { 0, 0, 0 } };
  MotionSpec motion{ { 0, 37, 0 }, { 2, 0, 0 }, 7.0f, MotionRepeat::backAndForth };

  // 86404 s is 10 s into a there-and-back of 14 s, and 3 s into a period of 7 s.
  const auto pose = constantMotionPose(base, motion, 86404.0);
  EXPECT_EQ(pose.position, glm::vec3(9, 2, 3));

  const double angle = std::fmod(37.0 * 86404.0, 360.0);
  expectSameTurn(pose.rotation, glm::angleAxis(glm::radians(static_cast<float>(angle)), glm::vec3(0, 1, 0)));

  motion.repeat = MotionRepeat::restart;
  EXPECT_EQ(constantMotionPose(base, motion, 86404.0).position, glm::vec3(7, 2, 3));

  motion.period = 0.0f;
  EXPECT_EQ(constantMotionPose(base, motion, 86404.0).position, glm::vec3(172809, 2, 3));
}

TEST(ConstantMotionPose, SpinsAboutTheObjectsOwnAxes)
{
  const MotionPose base{ { 0, 0, 0 }, { 90, 0, 0 } };
  const auto pose = constantMotionPose(base, { { 0, 0, 30 } }, 1.0);

  const auto expected = eulerDegreesToQuat(base.rotation) * glm::angleAxis(glm::radians(30.0f), glm::vec3(0, 0, 1));
  expectSameTurn(pose.rotation, expected);
}

TEST(ConstantMotion, MovesItsObjectWhichStateDeltasCarry)
{
  Server server;
  StateDeltaStream stream;
  DeltaWire wire;

  for (uint64_t tick = 1; tick <= 3; ++tick)
  {
    server.run(tick);
    const auto delta = stream.next(*server.scene.objectManager, SceneStatus::running);
    EXPECT_EQ(wire.sentUuids(stream, delta), std::set<std::string>{ uuids::to_string(server.mover->getUUID()) });
  }

  EXPECT_NEAR(server.x(), 3.0f, 1e-4f);
  server.expectTurnedTicks(3);
}

TEST(ConstantMotion, APauseDoesNotJump)
{
  Server server;
  server.run(10);

  server.runner.pause(10);
  server.runner.resume(500);
  server.tick = 500;
  server.run(501);

  EXPECT_NEAR(server.x(), 11.0f, 1e-4f);
  server.expectTurnedTicks(11);
}

TEST(ConstantMotion, APositionWriteRestartsTheTravelFromThere)
{
  Server server;
  server.run(10);

  transformOf(server.mover)->setPosition({ 100, 0, 0 });
  server.run(13);

  EXPECT_NEAR(server.x(), 103.0f, 1e-4f);
  server.expectTurnedTicks(13);
}

TEST(ConstantMotion, RotationAndScaleWritesLeaveTheTravelItsPhase)
{
  Server server;
  server.motion->setPeriod(0.5f);

  // Written every tick, as a script would, past the end of the 30 tick period.
  for (uint64_t tick = 1; tick <= 40; ++tick)
  {
    server.run(tick);
    transformOf(server.mover)->setRotation({ 0, 0, 10 });
    transformOf(server.mover)->setScale(glm::vec3(1.0f + static_cast<float>(tick)));
  }

  server.run(41);

  EXPECT_NEAR(server.x(), 11.0f, 1e-3f);
  // One tick of turning on from the last write.
  expectSameTurn(transformOf(server.mover)->getLocalRotation(),
                 eulerDegreesToQuat({ 0, 0, 10 }) * glm::angleAxis(glm::radians(1.5f), glm::vec3(0, 1, 0)));
  EXPECT_EQ(transformOf(server.mover)->getLocalScale(), glm::vec3(41));
}

TEST(ConstantMotion, AChangedValueCarriesOnFromTheCurrentPose)
{
  Server server;
  server.run(10);

  server.motion->setVelocity({ 0, 60, 0 });
  server.run(12);

  expectNear(transformOf(server.mover)->getLocalPosition(), { 10, 2, 0 }, 1e-4f);
}

TEST(ConstantMotion, ARigidBodyOrARemovedComponentEndsTheMotion)
{
  Server server;
  server.run(10);

  server.mover->removeComponent(server.motion);
  server.run(20);
  EXPECT_NEAR(server.x(), 10.0f, 1e-4f);

  // Added again it starts from here, not where the old one would be.
  server.mover->addComponent(server.motion);
  server.run(21);
  EXPECT_NEAR(server.x(), 11.0f, 1e-4f);

  fixtures::addRigidBody(server.mover);
  server.run(30);
  EXPECT_NEAR(server.x(), 11.0f, 1e-4f);
}

TEST(ConstantMotion, StopRestoresTheAuthoredPoseAndOnlyAuthoredValuesAreKept)
{
  Server server;
  server.run(30);
  ASSERT_NE(server.x(), 0.0f);

  server.scene.objectManager->stop();

  EXPECT_EQ(server.x(), 0.0f);
  EXPECT_EQ(transformOf(server.mover)->getLocalRotation(), glm::vec3(0));

  server.motion->setPeriod(3.0f);
  server.motion->setRepeat(MotionRepeat::backAndForth);
  EXPECT_EQ(server.motion->serialize().size(), 5u);

  ConstantMotion loaded;
  loaded.loadFromJSON(server.motion->serialize());
  EXPECT_EQ(loaded.serialize(), server.motion->serialize());
  EXPECT_THROW(loaded.loadFromJSON({ { "repeat", "sideways" } }), RefusedPayload);
}
