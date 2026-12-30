#include <gtest/gtest.h>

#include "ConstantMotionServer.h"
#include "DeltaWire.h"
#include "Replication.h"
#include "StateDeltaStream.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "TransformError.h"
#include "TransformWire.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace {
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::Scene;
  using fixtures::transformOf;
  using transformError::degreesBetween;
  using transformError::distanceBetween;
  using transformError::maxPositionError;
  using transformError::maxRotationError;
  using transformWire::Cell;
  using transformWire::Entry;

  constexpr std::size_t headerBytes = sizeof(uint64_t) + sizeof(float) + sizeof(uint32_t);

  void snapshotInto(const Scene& source, const Scene& target)
  {
    net::Message snapshot(net::MessageType::snapshot);
    source.objectManager->pack(snapshot);

    net::MessageReader reader(snapshot);
    target.objectManager->unpack(reader);
  }

  // A scene, a view of it and the stream between them, with the first, exact delta already delivered.
  struct Streamed {
    Scene server = makeScene();
    Scene view = makeScene();
    std::vector<std::shared_ptr<Object>> objects;
    StateDeltaStream stream;
    DeltaWire wire;

    explicit Streamed(const std::vector<glm::vec3>& positions)
    {
      for (const auto& position : positions)
      {
        objects.push_back(addObject(server, "Object " + std::to_string(objects.size()), position));
      }

      snapshotInto(server, view);
      static_cast<void>(send());
    }

    [[nodiscard]] std::optional<net::Message> send()
    {
      auto delta = stream.next(*server.objectManager, SceneStatus::running);
      wire.deliver(stream, delta, view);

      return delta;
    }

    [[nodiscard]] std::shared_ptr<Transform> source(const std::size_t index = 0) const
    {
      return transformOf(objects[index]);
    }

    [[nodiscard]] std::shared_ptr<Transform> shown(const std::size_t index = 0) const
    {
      return transformOf(view.objectManager->getObjectByUUID(objects[index]->getUUID()));
    }

    // The entries of the next delta, which is applied to the view too.
    [[nodiscard]] std::vector<replication::StateDeltaEntry> sendEntries()
    {
      std::vector<replication::StateDeltaEntry> entries;
      if (const auto delta = send())
      {
        static_cast<void>(replication::readStateDelta(*delta, wire.view,
          [&](const replication::StateDeltaEntry& entry, const replication::StateDeltaClock&) {
            entries.push_back(entry);
          }));
      }

      return entries;
    }
  };

  std::vector<glm::vec3> spread(const int count, const glm::vec3& center)
  {
    std::mt19937 random(7);
    std::uniform_real_distribution<float> offset(-150.0f, 150.0f);

    std::vector<glm::vec3> positions;
    for (int i = 0; i < count; ++i)
    {
      const float x = offset(random);
      const float y = offset(random);
      const float z = offset(random);
      positions.push_back(center + glm::vec3(x, y, z));
    }

    return positions;
  }

  // Moves and turns every body and returns the delta's bytes per body, header included.
  double bytesPerMovingBody(Streamed& streamed)
  {
    for (std::size_t i = 0; i < streamed.objects.size(); ++i)
    {
      streamed.source(i)->move({ 0.37f, -0.21f, 0.11f });
      streamed.source(i)->setRotation({ 1.3f * static_cast<float>(i), -2.7f, 0.9f });
    }

    const auto delta = streamed.send();

    return delta ? static_cast<double>(delta->size()) / static_cast<double>(streamed.objects.size()) : 0.0;
  }

  void expectViewClose(const Streamed& streamed)
  {
    for (std::size_t i = 0; i < streamed.objects.size(); ++i)
    {
      EXPECT_LT(distanceBetween(streamed.shown(i)->getLocalPosition(), streamed.source(i)->getLocalPosition()),
                maxPositionError);
      EXPECT_LT(degreesBetween(streamed.shown(i)->getLocalRotation(), streamed.source(i)->getLocalRotation()),
                maxRotationError);
    }
  }

  void expectExact(const replication::StateDeltaEntry& entry, const Transform& transform)
  {
    ASSERT_TRUE(entry.position && entry.rotation && entry.scale);
    EXPECT_EQ(*entry.position, transform.getLocalPosition());
    EXPECT_EQ(*entry.rotation, transform.getLocalRotation());
    EXPECT_EQ(*entry.scale, transform.getLocalScale());
  }

  // A value the 1/256 step cannot hold.
  constexpr float offStep = 1.2345678f;

  // The next delta is exact, and after an ordinary move the one after it is rounded again.
  void expectExactThenRounded(Streamed& streamed)
  {
    const auto marked = streamed.sendEntries();
    ASSERT_EQ(marked.size(), 1u);
    expectExact(marked.front(), *streamed.source());

    streamed.source()->setPosition({ offStep * 3.0f, 0.0f, 0.0f });
    const auto moved = streamed.sendEntries();
    ASSERT_EQ(moved.size(), 1u);
    ASSERT_TRUE(moved.front().position.has_value());
    EXPECT_NE(moved.front().position->x, offStep * 3.0f);
    EXPECT_NEAR(moved.front().position->x, offStep * 3.0f, maxPositionError);
  }

  using Bytes = std::vector<uint8_t>;

  // A delta of a good entry for id 1 at x = 2, then the given entry bytes.
  net::Message deltaEndingWith(const Bytes& last)
  {
    net::Message message(net::MessageType::stateDelta);
    message.write<uint64_t>(1);
    message.write(1.0f / 60.0f);
    message.write<uint32_t>(2);

    Cell cell(0);
    Entry first;
    first.id = 1;
    first.position = glm::vec3(2.0f, 0.0f, 0.0f);
    transformWire::packEntry(message, first, cell);
    message.appendBytes(last);

    return message;
  }

  // Flags, id, then a position of x = 3 in the zero cell.
  const Bytes goodEntry = { 0x01, 1, 0, 3, 0, 0, 0, 0 };
}

TEST(StateDeltaParts, AViewAppliesTheEntriesBeforeAMalformedOne)
{
  const auto source = makeScene();
  const auto object = addObject(source, "Object");
  DeltaWire wire;
  ASSERT_EQ(wire.assign(object->getUUID()), 1u);

  const auto target = makeScene();
  snapshotInto(source, target);
  const auto shown = transformOf(target.objectManager->getObjectByUUID(object->getUUID()));

  EXPECT_THROW(replication::unpackStateDelta(*target.objectManager, deltaEndingWith({ 0x21, 1 }), wire.view),
               net::MessageError);
  EXPECT_EQ(shown->getLocalPosition(), glm::vec3(2.0f, 0.0f, 0.0f));

  // The same builder with a good second entry is accepted.
  EXPECT_NO_THROW(replication::unpackStateDelta(*target.objectManager, deltaEndingWith(goodEntry), wire.view));
  EXPECT_EQ(shown->getLocalPosition(), glm::vec3(3.0f, 0.0f, 0.0f));
}

TEST(StateDeltaParts, MovingAndTurningBodiesAverageAtMostSixteenBytesAnywhere)
{
  for (const float distance : { 0.0f, 100000.0f })
  {
    Streamed streamed(spread(150, { distance, 0.0f, -distance }));
    const double bytes = bytesPerMovingBody(streamed);

    RecordProperty("bytesPerBody" + std::to_string(static_cast<int>(distance)), std::to_string(bytes));
    EXPECT_GT(bytes, 0.0) << distance;
    EXPECT_LE(bytes, 16.0) << distance;
    expectViewClose(streamed);
  }
}

TEST(StateDeltaParts, InterleavedCellsAllDecode)
{
  std::vector<glm::vec3> positions;
  for (int i = 0; i < 10; ++i)
  {
    positions.emplace_back(i % 2 == 0 ? 0.0f : 1000.0f, static_cast<float>(i), 0.0f);
  }

  Streamed streamed(positions);
  for (std::size_t i = 0; i < positions.size(); ++i)
  {
    streamed.source(i)->move({ 0.5f, 0.0f, 0.0f });
  }

  const auto delta = streamed.send();

  // Sorted by cell, so only one entry names one: cell (4, 0, 0).
  ASSERT_TRUE(delta.has_value());
  EXPECT_EQ(delta->size(), headerBytes + 10 * 8 + 3);
  for (std::size_t i = 0; i < positions.size(); ++i)
  {
    EXPECT_EQ(streamed.shown(i)->getLocalPosition(), positions[i] + glm::vec3(0.5f, 0.0f, 0.0f)) << i;
  }
}

TEST(StateDeltaParts, OnlyTheChangedPartIsSent)
{
  Streamed streamed({ glm::vec3(0.0f) });

  streamed.source()->setPosition({ 1.0f, 0.0f, 0.0f });
  auto entries = streamed.sendEntries();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_TRUE(entries[0].position && !entries[0].rotation && !entries[0].scale);

  streamed.source()->setRotation({ 0.0f, 90.0f, 0.0f });
  entries = streamed.sendEntries();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_TRUE(!entries[0].position && entries[0].rotation && !entries[0].scale);

  streamed.source()->setScale({ 2.0f, 2.0f, 2.0f });
  entries = streamed.sendEntries();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_TRUE(!entries[0].position && !entries[0].rotation && entries[0].scale);
}

TEST(StateDeltaParts, AValueWrittenBackIsStillSent)
{
  Streamed streamed({ glm::vec3(0.0f) });

  streamed.source()->setRotation({ 0.0f, 90.0f, 0.0f });
  streamed.source()->setRotation({ 0.0f, 0.0f, 0.0f });
  const auto entries = streamed.sendEntries();

  ASSERT_EQ(entries.size(), 1u);
  EXPECT_TRUE(!entries[0].position && entries[0].rotation && !entries[0].scale);
}

TEST(StateDeltaParts, APartLeftOutKeepsTheViewsExactValue)
{
  Streamed streamed({ glm::vec3(0.0f) });
  streamed.source()->setRotation({ offStep, offStep, offStep });
  streamed.source()->setScale({ offStep, 1.0f, 1.0f });
  streamed.shown()->setRotation({ offStep, offStep, offStep });
  streamed.shown()->setScale({ offStep, 1.0f, 1.0f });
  // Takes the writes above, so that only the position is left to send.
  static_cast<void>(streamed.send());
  streamed.shown()->setRotation({ offStep, offStep, offStep });

  streamed.source()->setPosition({ 3.0f, 0.0f, 0.0f });
  static_cast<void>(streamed.send());

  EXPECT_EQ(streamed.shown()->getLocalPosition(), glm::vec3(3.0f, 0.0f, 0.0f));
  EXPECT_EQ(streamed.shown()->getLocalRotation(), glm::vec3(offStep, offStep, offStep));
  EXPECT_EQ(streamed.shown()->getLocalScale(), glm::vec3(offStep, 1.0f, 1.0f));
}

TEST(StateDeltaParts, AStartedOrStoppedTransformGoesOutExact)
{
  Streamed streamed({ glm::vec3(offStep) });

  streamed.server.objectManager->start();
  expectExactThenRounded(streamed);

  streamed.server.objectManager->stop();
  expectExactThenRounded(streamed);
}

TEST(StateDeltaParts, APositionBeyondTheCellsGoesOutExact)
{
  Streamed streamed({ glm::vec3(0.0f), glm::vec3(0.0f) });
  streamed.source(0)->setRotation({ offStep, offStep, offStep });
  streamed.source(0)->setScale({ offStep, 1.0f, 1.0f });
  static_cast<void>(streamed.send());

  streamed.source(0)->setPosition({ 2.0e9f, 0.0f, 0.0f });
  streamed.source(1)->setPosition({ offStep, 0.0f, 0.0f });
  const auto entries = streamed.sendEntries();

  // The one without a cell comes first.
  ASSERT_EQ(entries.size(), 2u);
  EXPECT_EQ(entries[0].uuid, streamed.objects[0]->getUUID());
  expectExact(entries[0], *streamed.source(0));

  EXPECT_FALSE(entries[1].rotation.has_value());
  ASSERT_TRUE(entries[1].position.has_value());
  EXPECT_NE(entries[1].position->x, offStep);
}

TEST(StateDeltaParts, AReparentedTransformGoesOutExact)
{
  Streamed streamed({ glm::vec3(offStep) });
  const auto parent = addObject(streamed.server, "Parent");
  static_cast<void>(streamed.send());

  streamed.objects.front()->setParent(parent);
  // The view does not have the parent; only what is sent matters here.
  streamed.view = makeScene();

  expectExactThenRounded(streamed);
}

TEST(StateDeltaParts, AnUnpackedTransformGoesOutExact)
{
  Streamed streamed({ glm::vec3(0.0f) });
  const auto unpack = [&]
  {
    net::Message message(net::MessageType::editComponent);
    message.write(glm::vec3(offStep));
    message.write(glm::vec3(0.0f));
    message.write(glm::vec3(1.0f));
    net::MessageReader reader(message);
    streamed.source()->unpack(reader);
  };

  unpack();
  expectExactThenRounded(streamed);

  // Unpacking what it already holds changes nothing.
  unpack();
  static_cast<void>(streamed.send());
  unpack();
  EXPECT_TRUE(streamed.sendEntries().empty());
}

TEST(StateDeltaParts, EachPartHasItsOwnUpdateId)
{
  const auto scene = makeScene();
  const auto transform = transformOf(addObject(scene, "Object"));
  const auto before = Transform::latestUpdateID();

  transform->setPosition({ 1.0f, 0.0f, 0.0f });

  EXPECT_GT(transform->getPositionUpdateID(), before);
  EXPECT_EQ(transform->getPositionUpdateID(), transform->getLocalUpdateID());
  EXPECT_LE(transform->getRotationUpdateID(), before);
  EXPECT_LE(transform->getScaleUpdateID(), before);
  EXPECT_LE(transform->getMarkedUpdateID(), before);

  transform->markReparented();

  EXPECT_EQ(transform->getMarkedUpdateID(), transform->getLocalUpdateID());
  EXPECT_LT(transform->getPositionUpdateID(), transform->getMarkedUpdateID());
}

TEST(StateDeltaParts, AMovedObjectSendsPositionAndRotationWhateverElseChanged)
{
  // A spin leaves the position alone, and a velocity the rotation, so each is a part no tick rewrites.
  for (const bool spinning : { true, false })
  {
    fixtures::MotionServer server;
    server.motion->setVelocity(spinning ? glm::vec3(0.0f) : glm::vec3(60.0f, 0.0f, 0.0f));
    server.motion->setSpin(spinning ? glm::vec3(0.0f, 90.0f, 0.0f) : glm::vec3(0.0f));
    for (int i = 0; i < 3; ++i)
    {
      static_cast<void>(server.frame());
    }

    ASSERT_TRUE(server.entries(server.frame()).empty()) << spinning;

    const auto sent = server.frame([&] { transformOf(server.mover)->setScale(glm::vec3(2.0f)); });

    ASSERT_TRUE(sent.delta.has_value());
    int entries = 0;
    static_cast<void>(replication::readStateDelta(*sent.delta, server.wire.view,
      [&](const replication::StateDeltaEntry& entry, const replication::StateDeltaClock&) {
        ++entries;
        EXPECT_TRUE(entry.position.has_value()) << spinning;
        EXPECT_TRUE(entry.rotation.has_value()) << spinning;
        EXPECT_TRUE(entry.scale.has_value()) << spinning;
      }));
    EXPECT_EQ(entries, 1) << spinning;
  }
}
