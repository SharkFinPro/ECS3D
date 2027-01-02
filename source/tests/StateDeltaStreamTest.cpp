#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "DeltaWire.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "Replication.h"
#include "StateDeltaStream.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::Scene;
  using fixtures::transformOf;

  // Flags and three vectors, plus the id: one byte below 128, two below 16384.
  constexpr std::size_t exactBytes = 1 + 3 * sizeof(glm::vec3);
  // Flags and three 16 bit offsets, plus the id.
  constexpr std::size_t positionBytes = 1 + 3 * sizeof(int16_t);
  constexpr std::size_t headerBytes = sizeof(uint64_t) + sizeof(float) + sizeof(uint32_t);

  std::vector<std::shared_ptr<Object>> addObjects(const Scene& scene, const int count)
  {
    std::vector<std::shared_ptr<Object>> objects;
    for (int i = 0; i < count; ++i)
    {
      objects.push_back(addObject(scene, "Object " + std::to_string(i)));
    }

    return objects;
  }

  std::optional<net::Message> nextRunning(StateDeltaStream& stream, const Scene& scene)
  {
    return stream.next(*scene.objectManager, SceneStatus::running);
  }

  std::string idOf(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  void snapshotInto(const Scene& source, const Scene& target)
  {
    net::Message snapshot(net::MessageType::snapshot);
    source.objectManager->pack(snapshot);

    net::MessageReader reader(snapshot);
    target.objectManager->unpack(reader);
  }

  std::shared_ptr<Object> viewOf(const Scene& view, const std::shared_ptr<Object>& object)
  {
    return view.objectManager->getObjectByUUID(object->getUUID());
  }
}

TEST(StateDeltaStream, AThousandObjectsAtRestAreSentOnce)
{
  const auto scene = makeScene();
  addObjects(scene, 1000);
  StateDeltaStream stream;

  const auto first = nextRunning(stream, scene);
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(first->size(), headerBytes + 1000 * exactBytes + 127 + 873 * 2);

  for (int tick = 0; tick < 3; ++tick)
  {
    EXPECT_FALSE(nextRunning(stream, scene).has_value());
  }
}

TEST(StateDeltaStream, OnlyTheObjectsThatMovedAreSent)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto objects = addObjects(scene, 1000);
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  std::set<std::string> moved;
  for (std::size_t i = 0; i < objects.size(); i += 100)
  {
    transformOf(objects[i])->setPosition({ 1, 0, 0 });
    moved.insert(idOf(objects[i]));
  }

  const auto delta = nextRunning(stream, scene);

  ASSERT_TRUE(delta.has_value());
  // Ids 1 and 101 take one byte, the other eight two.
  EXPECT_EQ(delta->size(), headerBytes + 10 * positionBytes + 2 + 8 * 2);
  EXPECT_EQ(wire.sentUuids(stream, delta), moved);
}

TEST(StateDeltaStream, WhatChangesWhileStoppedGoesOutWithTheFirstRunningDelta)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto first = addObject(scene, "First");
  const auto second = addObject(scene, "Second");
  addObject(scene, "Third");
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  transformOf(first)->setPosition({ 1, 0, 0 });
  EXPECT_FALSE(stream.next(*scene.objectManager, SceneStatus::stopped).has_value());

  transformOf(second)->setPosition({ 2, 0, 0 });
  EXPECT_FALSE(stream.next(*scene.objectManager, SceneStatus::stopped).has_value());

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)), (std::set<std::string>{ idOf(first), idOf(second) }));
}

TEST(StateDeltaStream, AnAnimatingRunningSceneSendsAnEmptyDelta)
{
  const auto scene = makeScene();
  addObject(scene, "Still");
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  const auto next = [&](const SceneStatus status, const bool animating)
  {
    return stream.next(*scene.objectManager, status, {}, nullptr, animating);
  };

  const auto delta = next(SceneStatus::running, true);
  ASSERT_TRUE(delta.has_value());
  EXPECT_EQ(delta->size(), headerBytes);
  EXPECT_FALSE(next(SceneStatus::running, false).has_value());
  EXPECT_FALSE(next(SceneStatus::paused, true).has_value());
  EXPECT_FALSE(next(SceneStatus::stopped, true).has_value());
}

TEST(StateDeltaStream, APausedSceneSendsOnlyWhatMoved)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addObject(scene, "Still");
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  EXPECT_FALSE(stream.next(*scene.objectManager, SceneStatus::paused).has_value());

  transformOf(object)->setPosition({ 1, 0, 0 });

  const auto moved = stream.next(*scene.objectManager, SceneStatus::paused);
  EXPECT_EQ(wire.sentUuids(stream, moved), std::set<std::string>{ idOf(object) });
  EXPECT_FALSE(stream.next(*scene.objectManager, SceneStatus::paused).has_value());
}

TEST(StateDeltaStream, AnObjectThatMovedAwayAndBackIsStillSent)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  transformOf(object)->setPosition({ 5, 0, 0 });
  transformOf(object)->setPosition({ 0, 0, 0 });

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)), std::set<std::string>{ idOf(object) });
}

TEST(StateDeltaStream, AChildIsNotSentWhenOnlyItsParentMoves)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto view = makeScene();
  const auto parent = addObject(scene, "Parent");
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  transformOf(child)->setPosition({ 1, 0, 0 });
  snapshotInto(scene, view);

  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  transformOf(parent)->setPosition({ 10, 0, 0 });
  const auto delta = nextRunning(stream, scene);

  EXPECT_EQ(wire.sentUuids(stream, delta), std::set<std::string>{ idOf(parent) });

  wire.deliver(stream, delta, view);
  fixtures::expectNear(transformOf(viewOf(view, child))->getPosition(), glm::vec3(11, 0, 0));
}

TEST(StateDeltaStream, AnObjectAddedLaterIsSent)
{
  DeltaWire wire;
  const auto scene = makeScene();
  addObject(scene, "First");
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  const auto later = addObject(scene, "Later");

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)), std::set<std::string>{ idOf(later) });
}

TEST(StateDeltaStream, AReparentedObjectIsSentAgain)
{
  DeltaWire wire;
  const auto scene = makeScene();
  addObject(scene, "First");
  const auto second = addObject(scene, "Second");
  const auto child = addObject(scene, "Child");
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  child->setParent(second);

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)), std::set<std::string>{ idOf(child) });
}

TEST(StateDeltaStream, AChildIsSentWhenItsParentLosesOrGainsItsTransform)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto parent = addObject(scene, "Parent");
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  const auto parentTransform = transformOf(parent);
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  parent->removeComponent(parentTransform);

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)), std::set<std::string>{ idOf(child) });

  parent->addComponent(parentTransform);

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)), std::set<std::string>{ idOf(child) });
}

TEST(StateDeltaStream, StoppingAndStartingSendsEveryObjectAgain)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto objects = addObjects(scene, 3);
  scene.objectManager->start();
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());
  ASSERT_FALSE(nextRunning(stream, scene).has_value());

  scene.objectManager->stop();
  scene.objectManager->start();

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)),
            (std::set<std::string>{ idOf(objects[0]), idOf(objects[1]), idOf(objects[2]) }));
}

TEST(StateDeltaStream, AViewThatJoinsMidRunMatchesAfterOnlyTheFollowingDeltas)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto view = makeScene();
  const auto objects = addObjects(scene, 3);
  scene.objectManager->start();
  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  // One change already sent, one not yet sent when the snapshot is taken.
  transformOf(objects[0])->setPosition({ 1, 2, 3 });
  ASSERT_TRUE(nextRunning(stream, scene).has_value());
  transformOf(objects[1])->setRotation({ 0, 90, 0 });
  snapshotInto(scene, view);

  wire.deliver(stream, nextRunning(stream, scene), view);
  transformOf(objects[2])->setScale({ 2, 2, 2 });
  wire.deliver(stream, nextRunning(stream, scene), view);

  for (const auto& object : objects)
  {
    const auto expected = transformOf(object);
    const auto actual = transformOf(viewOf(view, object));

    EXPECT_EQ(actual->getLocalPosition(), expected->getLocalPosition());
    EXPECT_EQ(actual->getLocalRotation(), expected->getLocalRotation());
    EXPECT_EQ(actual->getLocalScale(), expected->getLocalScale());
  }
}

TEST(StateDeltaStream, ASleepingSceneStaysSilentUntilSomethingIsPushed)
{
  DeltaWire wire;
  const auto scene = makeScene();
  const auto floor = addObject(scene, "Floor", { 0, -1, 0 }, { 20, 1, 20 });
  fixtures::addBoxCollider(floor);
  const auto box = addObject(scene, "Box", { 0, 1, 0 }, glm::vec3(1));
  fixtures::addBoxCollider(box);
  const auto body = physicsFixtures::addBody(box, true);

  CollisionSystem collisions;
  constexpr float tick = 1.0f / 50.0f;
  const auto step = [&]
  {
    PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
    collisions.fixedUpdate(*scene.objectManager, tick);
  };

  for (int i = 0; i < 150; ++i)
  {
    step();
  }
  ASSERT_TRUE(body->isAsleep());

  StateDeltaStream stream;
  ASSERT_TRUE(nextRunning(stream, scene).has_value());

  for (int i = 0; i < 10; ++i)
  {
    step();
    EXPECT_FALSE(nextRunning(stream, scene).has_value());
  }

  body->addPendingForce({ 0.2f / (PhysicsSystem::unitsPerMeter * tick), 0, 0 }, transformOf(box)->getPosition(),
                        ForceMode::velocityChange);
  step();
  step();

  EXPECT_EQ(wire.sentUuids(stream, nextRunning(stream, scene)), std::set<std::string>{ idOf(box) });
}
