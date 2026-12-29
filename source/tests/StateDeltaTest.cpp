#include <gtest/gtest.h>

#include "Log.h"
#include "Replication.h"
#include "RingBufferSink.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "WireTypes.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::makeScene;
  using fixtures::Scene;
  using fixtures::transformOf;

  std::shared_ptr<Object> findByName(const Scene& scene, const std::string& name)
  {
    for (const auto& object : scene.objectManager->getAllObjects())
    {
      if (object->getName() == name)
      {
        return object;
      }
    }

    throw std::runtime_error("no object named " + name);
  }

  // The way a view actually comes to share uuids with the authority: it is sent the scene. Cloning any
  // other way would mean inventing matching uuids, which is not something the engine lets a caller do -
  // and pinning the delta against a scene built differently from the real one would prove less.
  void snapshotInto(const Scene& source, const Scene& target)
  {
    net::Message snapshot(net::MessageType::snapshot);
    source.objectManager->pack(snapshot);

    net::MessageReader reader(snapshot);
    target.objectManager->unpack(reader);
  }

  // Delivers a non-finite transform the way a peer would: straight off the wire, where Transform::unpack
  // refuses it.
  // Argument order follows Transform::unpack: position, rotation, scale.
  void unpackTransform(const std::shared_ptr<Object>& object, const glm::vec3& position,
                       const glm::vec3& rotation, const glm::vec3& scale)
  {
    net::Message message(net::MessageType::snapshot);
    message.write(position);
    message.write(rotation);
    message.write(scale);

    net::MessageReader reader(message);
    EXPECT_THROW(transformOf(object)->unpack(reader), RefusedPayload);
  }

  void writeClock(net::Message& message)
  {
    message.write<uint64_t>(1);
    message.write(1.0f / 60.0f);
  }

  net::Message deltaOf(const Scene& scene)
  {
    net::Message message(net::MessageType::stateDelta);
    replication::packStateDelta(message, *scene.objectManager);

    return message;
  }

  // The uuid strings a delta carries, in the order it carries them. Reading them back is what lets a
  // test say which entry sat where rather than assuming the sender's iteration order stays put.
  std::vector<std::string> entryUuids(const net::Message& message)
  {
    net::MessageReader reader(message);

    std::vector<std::string> uuidStrings;
    static_cast<void>(reader.read<uint64_t>());
    static_cast<void>(reader.read<float>());
    const uint32_t count = reader.read<uint32_t>();
    for (uint32_t i = 0; i < count; ++i)
    {
      uuidStrings.push_back(reader.readString());
      static_cast<void>(reader.read<glm::vec3>());
      static_cast<void>(reader.read<glm::vec3>());
      static_cast<void>(reader.read<glm::vec3>());
    }

    return uuidStrings;
  }

  // Mirrors MissedComponentEditLogTest's fixture: TearDown runs even when an ASSERT_* inside the test
  // body returns early, so a failing assertion can never leak the ring buffer sink or the lowered minimum
  // level into whichever test happens to run next.
  class StateDeltaLogTest : public testing::Test {
  protected:
    void TearDown() override
    {
      for (const auto& sink : m_addedSinks)
      {
        Log::removeSink(sink);
      }

      Log::setMinimumLevel(LogLevel::info);
    }

    std::shared_ptr<RingBufferSink> addRingBuffer()
    {
      Log::setMinimumLevel(LogLevel::trace);

      auto sink = std::make_shared<RingBufferSink>();
      Log::addSink(sink);
      m_addedSinks.push_back(sink);

      return sink;
    }

    std::vector<std::shared_ptr<LogSink>> m_addedSinks;
  };
}

TEST(StateDelta, ReproducesATransformOnTheReceivingScene)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto object = addObject(source, "Object");
  snapshotInto(source, target);

  transformOf(object)->setPosition({ 1.5f, -2.25f, 3.0f });
  transformOf(object)->setRotation({ 10, 20, 30 });
  transformOf(object)->setScale({ 2, 4, 8 });

  replication::unpackStateDelta(*target.objectManager, deltaOf(source));

  const auto replicated = transformOf(findByName(target, "Object"));

  // Compared exactly, because the path is exact: every value goes bit_cast, memcpy, bit_cast with no
  // arithmetic anywhere. A tolerance here would tell a reader the wire is approximate when it is not,
  // and would hide a single-bit corruption.
  EXPECT_EQ(replicated->getLocalPosition(), glm::vec3(1.5f, -2.25f, 3.0f));
  EXPECT_EQ(replicated->getLocalRotation(), glm::vec3(10, 20, 30));
  EXPECT_EQ(replicated->getLocalScale(), glm::vec3(2, 4, 8));
}

TEST(StateDelta, ApplyingAnUnchangedTransformLeavesTheWorldUpdateIDAlone)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto first = addObject(source, "First");
  const auto second = addObject(source, "Second");
  transformOf(first)->setPosition({ 1, 2, 3 });
  transformOf(second)->setRotation({ 10, 20, 30 });
  snapshotInto(source, target);

  const auto firstView = transformOf(findByName(target, "First"));
  const auto secondView = transformOf(findByName(target, "Second"));
  const auto firstID = firstView->getWorldUpdateID();
  const auto secondID = secondView->getWorldUpdateID();

  replication::unpackStateDelta(*target.objectManager, deltaOf(source));

  EXPECT_EQ(firstView->getWorldUpdateID(), firstID);
  EXPECT_EQ(secondView->getWorldUpdateID(), secondID);

  transformOf(first)->setPosition({ 4, 5, 6 });
  replication::unpackStateDelta(*target.objectManager, deltaOf(source));

  EXPECT_NE(firstView->getWorldUpdateID(), firstID);
  EXPECT_EQ(secondView->getWorldUpdateID(), secondID);
}

TEST(StateDelta, ADeltaThatDiffersInAnyOneVectorMovesTheWorldUpdateID)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto object = addObject(source, "Object");
  snapshotInto(source, target);

  const auto view = transformOf(findByName(target, "Object"));
  auto last = view->getWorldUpdateID();
  const auto expectChanged = [&]()
  {
    replication::unpackStateDelta(*target.objectManager, deltaOf(source));
    EXPECT_NE(view->getWorldUpdateID(), last);
    last = view->getWorldUpdateID();
  };

  transformOf(object)->setPosition({ 1, 0, 0 });
  expectChanged();

  transformOf(object)->setRotation({ 0, 45, 0 });
  expectChanged();

  transformOf(object)->setScale({ 1, 2, 1 });
  expectChanged();
}

TEST(StateDelta, SendsWhatARunningSceneShowsRatherThanWhatItWouldSave)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto object = addObject(source, "Object");
  snapshotInto(source, target);

  // The authority is always a started scene and a view never is, so a value leaves the live slot and
  // arrives in the authored one. Every other test here runs both ends stopped, where the two agree -
  // which is exactly where a regression in that routing would hide.
  source.objectManager->start();
  transformOf(object)->setPosition({ 4, 5, 6 });

  replication::unpackStateDelta(*target.objectManager, deltaOf(source));

  EXPECT_EQ(transformOf(findByName(target, "Object"))->getLocalPosition(), glm::vec3(4, 5, 6));

  // And the run did not touch what the scene would save.
  source.objectManager->stop();
  EXPECT_EQ(transformOf(object)->getLocalPosition(), glm::vec3(0));
}

TEST(StateDelta, CarriesLocalTransformsSoAHierarchyIsNotDoubleCounted)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto parent = addObject(source, "Parent");
  const auto child = addChildObject(source, "Child", parent);
  snapshotInto(source, target);

  transformOf(parent)->setPosition({ 10, 0, 0 });
  transformOf(child)->setPosition({ 1, 0, 0 });

  const auto message = deltaOf(source);
  EXPECT_EQ(entryUuids(message).size(), 2u);

  replication::unpackStateDelta(*target.objectManager, message);

  const auto replicatedChild = transformOf(findByName(target, "Child"));

  // The wire carries the child's own offset, and the receiver walks the parents itself. Sending the
  // combined value instead would land the child at 21 rather than 11 - and only under hierarchy, so a
  // flat scene would look perfectly fine.
  EXPECT_EQ(replicatedChild->getLocalPosition(), glm::vec3(1, 0, 0));
  fixtures::expectNear(replicatedChild->getPosition(), glm::vec3(11, 0, 0));
}

TEST(StateDelta, CarriesLocalTransformsUnderARotatedAndScaledParent)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto parent = addObject(source, "Parent");
  const auto child = addChildObject(source, "Child", parent);
  snapshotInto(source, target);

  transformOf(parent)->setPosition({ 10, 0, 0 });
  transformOf(parent)->setRotation({ 0, 90, 0 });
  transformOf(parent)->setScale({ 2, 3, 4 });
  transformOf(child)->setPosition({ 1, 5, 2 });

  replication::unpackStateDelta(*target.objectManager, deltaOf(source));

  const auto replicatedChild = transformOf(findByName(target, "Child"));

  fixtures::expectNear(replicatedChild->getLocalPosition(), transformOf(child)->getLocalPosition());

  // Local (1, 5, 2) scales by the parent to (2, 15, 8). A +90 degree turn about Y takes +X to -Z and +Z to
  // +X, so that becomes (8, 15, -2), and the parent's position adds (10, 0, 0). Had the wire carried the
  // world position, the local check above would see (18, 15, -2) instead of (1, 5, 2).
  fixtures::expectNear(replicatedChild->getPosition(), glm::vec3(18, 15, -2), 1e-4f);
  fixtures::expectNear(replicatedChild->getPosition(), transformOf(child)->getPosition(), 1e-4f);
}

TEST(StateDelta, AnEmptySceneStillPacksACount)
{
  const auto scene = makeScene();

  const auto message = deltaOf(scene);

  // The count leads the entries, so an empty scene is four bytes rather than nothing - and the receiver
  // reads a count of zero instead of running off the end of the payload.
  ASSERT_EQ(message.size(), sizeof(uint64_t) + sizeof(float) + sizeof(uint32_t));

  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<uint32_t>(), 0u);
}

TEST(StateDelta, TheTransformSettersNeverLetANonFiniteValueReachTheDelta)
{
  const auto source = makeScene();

  const auto healthy = addObject(source, "Healthy");
  const auto notANumber = addObject(source, "NotANumber");
  const auto infinite = addObject(source, "Infinite");
  const auto spinning = addObject(source, "Spinning");
  const auto scaled = addObject(source, "Scaled");

  constexpr float notFinite = std::numeric_limits<float>::quiet_NaN();
  constexpr float unbounded = std::numeric_limits<float>::infinity();

  transformOf(healthy)->setPosition({ 1, 2, 3 });
  unpackTransform(notANumber, { notFinite, 0, 0 }, { 0, 0, 0 }, { 1, 1, 1 });
  unpackTransform(infinite, { unbounded, 0, 0 }, { 0, 0, 0 }, { 1, 1, 1 });
  unpackTransform(spinning, { 0, 0, 0 }, { 0, notFinite, 0 }, { 1, 1, 1 });
  unpackTransform(scaled, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, unbounded });

  // The bad value never reaches the scene, so every object still goes out with finite data. packStateDelta's
  // own finite check is therefore defensive: no public path can make it fire.
  EXPECT_EQ(transformOf(notANumber)->getLocalPosition(), glm::vec3(0, 0, 0));
  EXPECT_EQ(transformOf(infinite)->getLocalPosition(), glm::vec3(0, 0, 0));
  EXPECT_EQ(transformOf(spinning)->getLocalRotation(), glm::vec3(0, 0, 0));
  EXPECT_EQ(transformOf(scaled)->getLocalScale(), glm::vec3(1, 1, 1));

  const auto sent = entryUuids(deltaOf(source));

  ASSERT_EQ(sent.size(), 5u);
  EXPECT_EQ(sent.front(), uuids::to_string(healthy->getUUID()));
}

TEST(StateDelta, SkipsAnObjectWithNoTransformAtAll)
{
  const auto source = makeScene();

  const auto healthy = addObject(source, "Healthy");

  auto bare = std::make_shared<Object>(std::vector<std::shared_ptr<Component>>{}, "Bare");
  source.objectManager->addObject(bare);

  const auto sent = entryUuids(deltaOf(source));

  // Nothing in the engine builds one of these today, but the delta is the wrong place to find out: the
  // sender reads three vectors off a component that is not there.
  ASSERT_EQ(sent.size(), 1u);
  EXPECT_EQ(sent.front(), uuids::to_string(healthy->getUUID()));
}

TEST_F(StateDeltaLogTest, LogsAnErrorOnceAndSkipsAnObjectWhoseTransformHasAForeignOwner)
{
  const auto sink = addRingBuffer();

  const auto source = makeScene();

  const auto healthy = addObject(source, "Healthy");
  const auto misowned = addObject(source, "Misowned");

  // Nothing in the engine can produce this: a component's owner is set once, by the addComponent that
  // attaches it. Reach in directly to prove the guard fires if it ever did.
  transformOf(misowned)->setOwner(healthy.get());

  const auto sent = entryUuids(deltaOf(source));

  ASSERT_EQ(sent.size(), 1u);
  EXPECT_EQ(sent.front(), uuids::to_string(healthy->getUUID()));

  // packStateDelta runs every server tick and the bad object stays bad forever, so a second call while
  // it is still foreign-owned must not log again - only the state going from healthy to broken is worth
  // an entry, not every tick it stays broken.
  entryUuids(deltaOf(source));

  const auto entries = sink->snapshot();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].level, LogLevel::error);
  EXPECT_EQ(entries[0].category, LogCategory::server);
  EXPECT_NE(entries[0].message.find(uuids::to_string(misowned->getUUID())), std::string::npos);

  // Once repaired the object drops out of the reported set, so breaking it again is worth a second entry.
  transformOf(misowned)->setOwner(misowned.get());
  ASSERT_EQ(entryUuids(deltaOf(source)).size(), 2u);
  ASSERT_EQ(sink->snapshot().size(), 1u);

  transformOf(misowned)->setOwner(healthy.get());
  ASSERT_EQ(entryUuids(deltaOf(source)).size(), 1u);
  EXPECT_EQ(sink->snapshot().size(), 2u);
}

TEST_F(StateDeltaLogTest, ChecksForAForeignOwnerEvenOnAnObjectThatDidNotChange)
{
  const auto sink = addRingBuffer();

  const auto source = makeScene();

  const auto healthy = addObject(source, "Healthy");
  const auto misowned = addObject(source, "Misowned");
  transformOf(misowned)->setOwner(healthy.get());

  net::Message message(net::MessageType::stateDelta);
  const auto count = replication::packStateDelta(message, *source.objectManager, Transform::latestUpdateID());

  EXPECT_EQ(count, 0u);
  EXPECT_EQ(sink->snapshot().size(), 1u);
}

TEST(StateDelta, AnEntryForAnObjectTheReceiverDoesNotHaveDoesNotDerailTheRest)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto first = addObject(source, "First");
  const auto unknown = addObject(source, "Unknown");
  const auto third = addObject(source, "Third");
  snapshotInto(source, target);

  // The receiver drops the middle one. Routine rather than exotic: the authority streams a delta for
  // everything it holds, and a view is always a little behind - it can have removed an object the
  // authority has not stopped sending yet.
  target.objectManager->removeObject(findByName(target, "Unknown"));
  target.objectManager->deleteObjectsMarkedForDeletion();

  transformOf(first)->setPosition({ 1, 0, 0 });
  transformOf(unknown)->setPosition({ 2, 0, 0 });
  transformOf(third)->setPosition({ 3, 0, 0 });

  const auto message = deltaOf(source);

  // Asserted rather than assumed: the whole point is an unresolvable entry with entries after it, and
  // if the sender's order ever changed this would quietly stop testing that.
  const auto sent = entryUuids(message);
  ASSERT_EQ(sent.size(), 3u);
  ASSERT_EQ(sent[1], uuids::to_string(unknown->getUUID()));

  replication::unpackStateDelta(*target.objectManager, message);

  // The unknown entry is skipped, but its bytes are still consumed - so everything after it lands where
  // it should instead of being read at an offset.
  EXPECT_EQ(transformOf(findByName(target, "First"))->getLocalPosition(), glm::vec3(1, 0, 0));
  EXPECT_EQ(transformOf(findByName(target, "Third"))->getLocalPosition(), glm::vec3(3, 0, 0));
}

TEST(StateDelta, AnEntryWithAnUnreadableUuidDoesNotDerailTheRest)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto object = addObject(source, "Object");
  snapshotInto(source, target);

  // Two entries by hand: a uuid that does not parse, then the real one. Same reasoning as above, for the
  // other way an entry can be unusable.
  net::Message message(net::MessageType::stateDelta);
  writeClock(message);
  message.write<uint32_t>(2);

  message.writeString("not-a-uuid");
  message.write(glm::vec3(0));
  message.write(glm::vec3(0));
  message.write(glm::vec3(0));

  message.writeString(uuids::to_string(object->getUUID()));
  message.write(glm::vec3(7, 8, 9));
  message.write(glm::vec3(90, 0, 0));
  message.write(glm::vec3(2, 2, 2));

  replication::unpackStateDelta(*target.objectManager, message);

  const auto replicated = transformOf(findByName(target, "Object"));

  // All three vectors, in the order the sender writes them (position, rotation, scale - the same order
  // Transform::pack uses). A round trip cannot catch a symmetric swap of rotation and scale, so this is
  // one of the two places the field order is pinned against a payload written by hand; see
  // TransformPackOrderMatchesUnpack below for the other.
  EXPECT_EQ(replicated->getLocalPosition(), glm::vec3(7, 8, 9));
  EXPECT_EQ(replicated->getLocalRotation(), glm::vec3(90, 0, 0));
  EXPECT_EQ(replicated->getLocalScale(), glm::vec3(2, 2, 2));
}

TEST(StateDelta, ATruncatedDeltaThrowsAfterApplyingWhatItAlreadyRead)
{
  const auto source = makeScene();
  const auto target = makeScene();

  const auto object = addObject(source, "Object");
  snapshotInto(source, target);

  net::Message message(net::MessageType::stateDelta);
  writeClock(message);
  message.write<uint32_t>(2);

  message.writeString(uuids::to_string(object->getUUID()));
  message.write(glm::vec3(1, 2, 3));
  message.write(glm::vec3(0));
  message.write(glm::vec3(1));

  // The second entry stops after its uuid.
  message.writeString(uuids::to_string(object->getUUID()));

  EXPECT_THROW(replication::unpackStateDelta(*target.objectManager, message), std::runtime_error);

  // Entries are applied as they are read - nothing is staged and nothing is rolled back - so the first
  // one is already in the scene when the second runs out. Pinned because it is the opposite of what a
  // caller would assume from a function that threw, and the next tick's delta is what repairs it.
  EXPECT_EQ(transformOf(findByName(target, "Object"))->getLocalPosition(), glm::vec3(1, 2, 3));
}

TEST(StateDelta, AnEmptyPayloadThrowsRatherThanReadingACountThatIsNotThere)
{
  const auto target = makeScene();

  const net::Message message(net::MessageType::stateDelta);

  EXPECT_THROW(replication::unpackStateDelta(*target.objectManager, message), std::runtime_error);
}

TEST(StateDelta, TransformUnpackReadsPositionRotationScaleInThatOrderAndPackWritesIt)
{
  // A round trip through pack and unpack would pass if both swapped the same two members, so each side is
  // pinned against hand-written order (position, rotation, scale, matching Transform::serialize and
  // packStateDelta), with three distinct vectors so a swap between any two lands on the wrong member.
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  const auto transform = transformOf(object);

  net::Message message(net::MessageType::editComponent);
  message.write(glm::vec3(1, 2, 3));
  message.write(glm::vec3(4, 5, 6));
  message.write(glm::vec3(7, 8, 9));

  net::MessageReader reader(message);
  transform->unpack(reader);

  EXPECT_EQ(transform->getLocalPosition(), glm::vec3(1, 2, 3));
  EXPECT_EQ(transform->getLocalRotation(), glm::vec3(4, 5, 6));
  EXPECT_EQ(transform->getLocalScale(), glm::vec3(7, 8, 9));

  net::Message packed(net::MessageType::editComponent);
  transform->pack(packed);

  net::MessageReader packedReader(packed);
  EXPECT_EQ(packedReader.read<ComponentType>(), ComponentType::transform);
  EXPECT_EQ(packedReader.read<glm::vec3>(), glm::vec3(1, 2, 3));
  EXPECT_EQ(packedReader.read<glm::vec3>(), glm::vec3(4, 5, 6));
  EXPECT_EQ(packedReader.read<glm::vec3>(), glm::vec3(7, 8, 9));
}

TEST(StateDelta, TheClockMakesTheRoundTripAndEachEntryReportsIt)
{
  const Scene source = makeScene();
  fixtures::addObject(source, "Mover");

  net::Message message(net::MessageType::stateDelta);
  replication::packStateDelta(message, *source.objectManager, 0, { 1234, 0.02f });

  int entries = 0;
  const auto clock = replication::readStateDelta(message,
    [&](const replication::StateDeltaEntry&, const replication::StateDeltaClock& header) {
      EXPECT_EQ(header.tick, 1234u);
      ++entries;
    });

  EXPECT_EQ(entries, 1);
  EXPECT_EQ(clock.tick, 1234u);
  EXPECT_EQ(clock.tickSeconds, 0.02f);
}

TEST(StateDelta, AClockOutOfRangeIsRefusedBeforeAnyEntryIsApplied)
{
  const Scene source = makeScene();
  const auto object = fixtures::addObject(source, "Mover");
  transformOf(object)->setPosition({ 1.0f, 2.0f, 3.0f });

  const Scene target = makeScene();
  snapshotInto(source, target);
  const auto view = findByName(target, "Mover");
  transformOf(object)->setPosition({ 9.0f, 9.0f, 9.0f });

  const replication::StateDeltaClock refused[] = {
    { 1, 0.0f },
    { 1, -1.0f },
    { 1, 1.5f },
    { 1, std::numeric_limits<float>::quiet_NaN() },
    { 1, std::numeric_limits<float>::infinity() },
    { replication::maxStateDeltaTick + 1, 0.02f }
  };

  for (const auto& clock : refused)
  {
    net::Message message(net::MessageType::stateDelta);
    replication::packStateDelta(message, *source.objectManager, 0, clock);

    EXPECT_THROW(replication::unpackStateDelta(*target.objectManager, message), std::runtime_error);
    EXPECT_EQ(transformOf(view)->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  }

  net::Message accepted(net::MessageType::stateDelta);
  replication::packStateDelta(accepted, *source.objectManager, 0, { replication::maxStateDeltaTick, 1.0f });
  replication::unpackStateDelta(*target.objectManager, accepted);

  EXPECT_EQ(transformOf(view)->getLocalPosition(), glm::vec3(9.0f));
}
