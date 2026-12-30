#include <gtest/gtest.h>

#include "DeltaWire.h"
#include "Log.h"
#include "ObjectIds.h"
#include "RingBufferSink.h"
#include "StateDeltaStream.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::Scene;
  using fixtures::transformOf;

  constexpr std::size_t pairBytes = sizeof(uint32_t) + sizeof(uuids::uuid);

  void copyScene(const Scene& source, const Scene& target)
  {
    net::Message snapshot(net::MessageType::snapshot);
    source.objectManager->pack(snapshot);

    net::MessageReader reader(snapshot);
    target.objectManager->unpack(reader);
  }

  void step(StateDeltaStream& stream, DeltaWire& wire, const Scene& server, const Scene& view)
  {
    const auto delta = stream.next(*server.objectManager, SceneStatus::running);
    wire.deliver(stream, delta, view);
  }

  [[nodiscard]] float xOf(const Scene& view, const uuids::uuid& uuid)
  {
    return transformOf(view.objectManager->getObjectByUUID(uuid))->getLocalPosition().x;
  }

  void destroy(const Scene& scene, const std::shared_ptr<Object>& object)
  {
    scene.objectManager->removeObject(object);
    scene.objectManager->deleteObjectsMarkedForDeletion();
  }

  net::Message idsMessage(const uint32_t count, const std::vector<uint32_t>& ids, const uuids::uuid& uuid)
  {
    net::Message message(net::MessageType::objectIds);
    message.write(count);
    for (const auto id : ids)
    {
      message.write(id);
      message.write(uuid);
    }

    return message;
  }
}

TEST(ObjectIds, AnObjectKeepsItsIdAndTheTableListsItOnce)
{
  const auto scene = makeScene();
  const auto uuid = addObject(scene, "Object")->getUUID();
  ServerObjectIds server;
  ViewObjectIds view;

  EXPECT_FALSE(server.buildTable().has_value());

  const auto id = server.idFor(uuid);
  EXPECT_EQ(server.idFor(uuid), id);

  const auto unsent = server.takeUnsent();
  ASSERT_TRUE(unsent.has_value());
  EXPECT_EQ(unsent->getType(), net::MessageType::objectIds);
  EXPECT_EQ(unsent->size(), sizeof(uint32_t) + pairBytes);
  EXPECT_FALSE(server.takeUnsent().has_value());

  view.receive(*unsent);
  EXPECT_EQ(view.uuidOf(id.value()), uuid);
  EXPECT_FALSE(view.uuidOf(id.value() + 1).has_value());

  view.clear();
  EXPECT_FALSE(view.uuidOf(id.value()).has_value());
}

TEST(ObjectIds, ALateJoinerFollowsDeltasFromTheTableAlone)
{
  const auto server = makeScene();
  const auto view = makeScene();
  const auto mover = addObject(server, "Mover");
  StateDeltaStream stream;
  DeltaWire earlier;
  const auto first = stream.next(*server.objectManager, SceneStatus::running);
  ASSERT_TRUE(first.has_value());
  earlier.deliverIds(stream.takeObjectIds());

  DeltaWire joiner;
  copyScene(server, view);
  joiner.deliverIds(stream.objectIdTable());

  transformOf(mover)->setPosition({ 4, 0, 0 });
  const auto delta = stream.next(*server.objectManager, SceneStatus::running);
  EXPECT_FALSE(stream.takeObjectIds().has_value());
  joiner.deliver(stream, delta, view);

  EXPECT_EQ(xOf(view, mover->getUUID()), 4.0f);
}

TEST(ObjectIds, ADestroyedObjectsIdIsRetiredAndASpawnedOneIsAnnounced)
{
  const auto server = makeScene();
  const auto view = makeScene();
  const auto kept = addObject(server, "Kept");
  const auto doomed = addObject(server, "Doomed");
  StateDeltaStream stream;
  DeltaWire wire;
  copyScene(server, view);
  step(stream, wire, server, view);
  ASSERT_EQ(wire.view.count(), 2u);

  destroy(server, doomed);
  // Nothing moved, so there is no delta, and the retirement still goes out.
  step(stream, wire, server, view);
  EXPECT_EQ(wire.view.count(), 1u);

  for (int i = 0; i < 20; ++i)
  {
    const auto spawned = addObject(server, "Spawned");
    step(stream, wire, server, view);
    destroy(server, spawned);
    step(stream, wire, server, view);
  }

  EXPECT_EQ(wire.view.count(), 1u);

  const auto spawned = addObject(server, "Last");
  copyScene(server, view);
  transformOf(spawned)->setPosition({ 2, 0, 0 });
  step(stream, wire, server, view);

  EXPECT_EQ(wire.view.count(), 2u);
  EXPECT_EQ(xOf(view, spawned->getUUID()), 2.0f);
  EXPECT_EQ(xOf(view, kept->getUUID()), 0.0f);
}

TEST(ObjectIds, AnObjectBroughtBackUnderItsUuidStillFollows)
{
  for (const bool deltaWhileGone : { false, true })
  {
    const auto server = makeScene();
    const auto view = makeScene();
    const auto object = addObject(server, "Object");
    StateDeltaStream stream;
    DeltaWire wire;
    copyScene(server, view);
    step(stream, wire, server, view);

    const auto uuid = object->getUUID();
    destroy(server, object);
    if (deltaWhileGone)
    {
      step(stream, wire, server, view);
    }

    server.objectManager->addObject(object);
    transformOf(object)->setPosition({ 6, 0, 0 });
    step(stream, wire, server, view);

    EXPECT_EQ(xOf(view, uuid), 6.0f) << deltaWhileGone;
    EXPECT_EQ(wire.view.count(), 1u) << deltaWhileGone;
  }
}

TEST(ObjectIds, StopAndRestartKeepTheIds)
{
  const auto server = makeScene();
  const auto view = makeScene();
  const auto uuid = addObject(server, "Object")->getUUID();
  copyScene(server, view);
  server.objectManager->start();
  StateDeltaStream stream;
  DeltaWire wire;
  step(stream, wire, server, view);

  server.objectManager->stop();
  server.objectManager->start();
  const auto delta = stream.next(*server.objectManager, SceneStatus::running);

  // The rebuilt tree holds the same uuids, so there is nothing to announce.
  EXPECT_FALSE(stream.takeObjectIds().has_value());
  ASSERT_TRUE(delta.has_value());
  EXPECT_EQ(wire.entryUuids(*delta), std::vector<std::string>{ uuids::to_string(uuid) });
}

TEST(ObjectIds, ASceneSwitchRetiresTheOldScenesIds)
{
  const auto first = makeScene();
  const auto second = makeScene();
  const auto view = makeScene();
  addObject(first, "A");
  addObject(first, "B");
  const auto other = addObject(second, "C");
  StateDeltaStream stream;
  DeltaWire wire;
  step(stream, wire, first, view);
  ASSERT_EQ(wire.view.count(), 2u);

  transformOf(other)->setPosition({ 1, 0, 0 });
  step(stream, wire, second, view);

  EXPECT_EQ(wire.view.count(), 1u);
}

TEST(ObjectIds, TheEndOfTheRangeLeavesNewObjectsOutAndLogsOnce)
{
  const auto scene = makeScene();
  const auto first = addObject(scene, "First")->getUUID();
  const auto second = addObject(scene, "Second")->getUUID();
  const auto third = addObject(scene, "Third")->getUUID();
  const auto sink = std::make_shared<RingBufferSink>();
  Log::addSink(sink);
  ServerObjectIds ids(std::numeric_limits<uint32_t>::max());

  EXPECT_EQ(ids.idFor(first), std::numeric_limits<uint32_t>::max());
  EXPECT_FALSE(ids.idFor(second).has_value());
  EXPECT_FALSE(ids.idFor(third).has_value());
  EXPECT_EQ(ids.idFor(first), std::numeric_limits<uint32_t>::max());
  EXPECT_EQ(sink->snapshot().size(), 1u);

  net::Message delta(net::MessageType::stateDelta);
  EXPECT_EQ(replication::packStateDelta(delta, *scene.objectManager, ids), 1u);

  Log::removeSink(sink);
}

TEST(ObjectIds, MalformedMessagesAreRefusedAndChangeNothing)
{
  const auto uuid = addObject(makeScene(), "Object")->getUUID();
  ViewObjectIds view;
  view.receive(idsMessage(1, { 7 }, uuid));
  ASSERT_EQ(view.count(), 1u);

  const auto whole = idsMessage(2, { 8, 9 }, uuid);
  const net::Message truncated(net::MessageType::objectIds, whole.bytes().first(whole.size() - 1));

  EXPECT_THROW(view.receive(net::Message(net::MessageType::objectIds)), net::MessageError);
  EXPECT_THROW(view.receive(truncated), net::MessageError);
  EXPECT_THROW(view.receive(idsMessage(1, { 8, 9 }, uuid)), net::MessageError);
  EXPECT_THROW(view.receive(idsMessage(std::numeric_limits<uint32_t>::max(), { 8 }, uuid)), net::MessageError);
  // The good pair ahead of the bad one is not taken either.
  EXPECT_THROW(view.receive(idsMessage(2, { 8, 0 }, uuid)), net::MessageError);

  EXPECT_EQ(view.count(), 1u);
  EXPECT_EQ(view.uuidOf(7), uuid);
}
