// Cuts every wire payload at every offset. The sanitize preset runs this under ASan/UBSan, which is what
// turns a read past the end of a short payload into a failure rather than a lucky pass.
#include <gtest/gtest.h>

#include "DeltaWire.h"
#include "TestPrinters.h"
#include "WireTruncation.h"
#include "WireTruncationFixtures.h"
#include "ServerLog.h"

#include <LogEntry.h>
#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <glm/vec3.hpp>
#include <memory>
#include <string>
#include <vector>

namespace {
  using fixtures::Scene;
  using fixtures::makeScene;
  using wiretest::buildResidentProject;
  using wiretest::buildSnapshotProject;
  using wiretest::buildTree;
  using wiretest::canonical;
  using wiretest::copyOf;
  using wiretest::forEachProperPrefix;
  using wiretest::makeProject;
  using wiretest::makeResidentScene;
  using wiretest::packInput;
  using wiretest::stateOf;
  using wiretest::uuidFrom;

  // The positions the delta test's objects held before the delta moved them: 1, 2, 3 on x, in order.
  void resetToOriginalPositions(const Scene& scene, const std::vector<std::shared_ptr<Object>>& order)
  {
    for (std::size_t i = 0; i < order.size(); ++i)
    {
      const auto object = scene.objectManager->getObjectByUUID(order[i]->getUUID());
      fixtures::transformOf(object)->setPosition({ 1.0f + static_cast<float>(i), 0.0f, 0.0f });
    }
  }
}


TEST(WireTruncationSweep, EveryPrefixOfASnapshotIsRefusedAndLeavesTheProjectIntact)
{
  const auto source = makeProject();
  buildSnapshotProject(source);

  net::Message snapshot(net::MessageType::snapshot);
  source.packer->pack(snapshot);

  const auto target = makeProject();
  buildResidentProject(target);
  const auto before = canonical(target.serializer->serialize());

  forEachProperPrefix(snapshot, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(target.packer->unpack(prefix));
    EXPECT_EQ(canonical(target.serializer->serialize()), before);
  });

  target.packer->unpack(snapshot);
  EXPECT_NE(canonical(target.serializer->serialize()), before);
  EXPECT_EQ(canonical(target.serializer->serialize()), canonical(source.serializer->serialize()));
}

TEST(WireTruncationSweep, EveryPrefixOfAStateDeltaIsRefusedAndAppliesOnlyWholeEntries)
{
  const auto source = makeScene();
  const auto first = addObject(source, "First", { 1.0f, 0.0f, 0.0f });
  const auto second = addObject(source, "Second", { 2.0f, 0.0f, 0.0f });
  const auto third = addChildObject(source, "Third", second);
  fixtures::transformOf(third)->setPosition({ 3.0f, 0.0f, 0.0f });

  const auto target = copyOf(source);

  // Moved only after the target copy, so the delta carries values the target does not have yet.
  fixtures::transformOf(first)->setPosition({ 11.0f, 5.0f, 5.0f });
  fixtures::transformOf(second)->setPosition({ 12.0f, 5.0f, 5.0f });
  fixtures::transformOf(third)->setPosition({ 13.0f, 5.0f, 5.0f });

  DeltaWire wire;
  const auto delta = wire.pack(*source.objectManager);

  // The count, then per entry: flags, a one byte id and three vec3.
  constexpr std::size_t entryBytes = 2 + 3 * sizeof(glm::vec3);
  constexpr std::size_t headerBytes = sizeof(uint64_t) + sizeof(float) + sizeof(uint32_t);
  ASSERT_EQ(delta.size(), headerBytes + 3 * entryBytes);

  const std::vector<std::shared_ptr<Object>> sourceOrder = source.objectManager->getAllObjects();

  forEachProperPrefix(delta, [&](const net::Message& prefix, const std::size_t length) {
    const auto fresh = copyOf(source);
    resetToOriginalPositions(fresh, sourceOrder);

    EXPECT_ANY_THROW(replication::unpackStateDelta(*fresh.objectManager, prefix, wire.view));

    // Each entry is read whole before it is applied, so exactly the entries that fit are applied.
    for (std::size_t i = 0; i < sourceOrder.size(); ++i)
    {
      const auto object = fresh.objectManager->getObjectByUUID(sourceOrder[i]->getUUID());
      const bool entryFit = length >= headerBytes + (i + 1) * entryBytes;
      const glm::vec3 expected = entryFit ? fixtures::transformOf(sourceOrder[i])->getLocalPosition()
                                          : glm::vec3(1.0f + static_cast<float>(i), 0.0f, 0.0f);

      EXPECT_EQ(fixtures::transformOf(object)->getLocalPosition(), expected) << "entry " << i;
    }
  });

  replication::unpackStateDelta(*target.objectManager, delta, wire.view);
  EXPECT_EQ(fixtures::transformOf(target.objectManager->getObjectByUUID(third->getUUID()))->getLocalPosition(),
            glm::vec3(13.0f, 5.0f, 5.0f));
}

TEST(WireTruncationSweep, EveryPrefixOfAnObjectSpawnedIsRefusedAndLeavesTheSceneIntact)
{
  const auto source = makeScene();
  const auto message = replication::buildObjectSpawned(*buildTree(source));

  const auto target = makeResidentScene();
  const auto before = stateOf(target);
  const auto objectCount = target.objectManager->getAllObjects().size();

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(replication::applyObjectSpawned(*target.objectManager, prefix));
    EXPECT_EQ(stateOf(target), before);
    EXPECT_EQ(target.objectManager->getAllObjects().size(), objectCount);
  });

  replication::applyObjectSpawned(*target.objectManager, message);
  EXPECT_EQ(target.objectManager->getAllObjects().size(), objectCount + 4);
  EXPECT_NE(stateOf(target), before);
}

TEST(WireTruncationSweep, ARefusedObjectSpawnedLeavesNoUuidBehindInTheScene)
{
  const auto source = makeScene();
  const auto message = replication::buildObjectSpawned(*buildTree(source));
  const auto spawned = source.objectManager->getAllObjects();

  const auto target = makeResidentScene();

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(replication::applyObjectSpawned(*target.objectManager, prefix));
  });

  ASSERT_EQ(spawned.size(), 4u);
  for (const auto& object : spawned)
  {
    EXPECT_EQ(target.objectManager->getObjectByUUID(object->getUUID()), nullptr);
  }

  replication::applyObjectSpawned(*target.objectManager, message);
  for (const auto& object : spawned)
  {
    EXPECT_NE(target.objectManager->getObjectByUUID(object->getUUID()), nullptr);
  }
}

TEST(WireTruncationSweep, EveryPrefixOfAnObjectDestroyedIsRefusedAndLeavesTheSceneIntact)
{
  const auto target = makeResidentScene();
  const auto victim = buildTree(target);
  const auto before = stateOf(target);

  const auto message = replication::buildObjectDestroyed(victim->getUUID());

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(replication::applyObjectDestroyed(*target.objectManager, prefix));
    EXPECT_EQ(stateOf(target), before);
  });

  replication::applyObjectDestroyed(*target.objectManager, message);
  EXPECT_NE(stateOf(target), before);
  EXPECT_EQ(target.objectManager->getObjectByUUID(victim->getUUID()), nullptr);
}

TEST(WireTruncationSweep, EveryPrefixOfAnObjectComponentsChangedIsRefused)
{
  const auto source = makeScene();
  const auto parent = buildTree(source);
  const auto unchanged = copyOf(source);
  const auto before = stateOf(unchanged);

  fixtures::addRigidBody(parent);
  addChildObject(source, "New Child", parent);

  const auto message = replication::buildObjectComponentsChanged(*parent);

  // An object that is unpacked in place stays as far along as the payload got - documented - so only
  // a cut inside the leading uuid, which is read before anything is touched, promises no change.
  constexpr std::size_t uuidBytes = sizeof(uint32_t) + 36;

  forEachProperPrefix(message, [&](const net::Message& prefix, const std::size_t length) {
    const auto target = copyOf(unchanged);

    EXPECT_ANY_THROW(replication::applyObjectComponentsChanged(*target.objectManager, prefix));

    if (length < uuidBytes)
    {
      EXPECT_EQ(stateOf(target), before);
    }
  });

  const auto target = copyOf(unchanged);
  replication::applyObjectComponentsChanged(*target.objectManager, message);
  EXPECT_NE(stateOf(target), before);
  EXPECT_EQ(stateOf(target), stateOf(source));
}

namespace {
  // Every prefix of a component edit is refused. One that ends before the component body has started is a
  // malformed payload and changes nothing; one inside the body is partiallyApplied, which a component
  // that unpacks field by field cannot avoid, unless it parses before it assigns (unchangedInBody).
  void expectEveryPrefixRefused(const Scene& scene, const net::Message& edit, const std::size_t bodyStart,
                                const bool unchangedInBody)
  {
    const auto before = stateOf(scene);

    forEachProperPrefix(edit, [&](const net::Message& prefix, const std::size_t length) {
      const auto result = replication::applyComponentEdit(*scene.objectManager, prefix);

      if (length < bodyStart)
      {
        EXPECT_EQ(result, replication::ComponentEditResult::malformedPayload);
        EXPECT_EQ(stateOf(scene), before);
      }
      else
      {
        EXPECT_EQ(result, replication::ComponentEditResult::partiallyApplied);

        if (unchangedInBody)
        {
          EXPECT_EQ(stateOf(scene), before);
        }
      }
    });
  }
}

TEST(WireTruncationSweep, EveryPrefixOfATransformEditIsRefused)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Edited", { 1.0f, 2.0f, 3.0f });
  const auto transform = fixtures::transformOf(object);

  transform->setPosition({ 7.0f, 8.0f, 9.0f });
  transform->setScale({ 2.0f, 2.0f, 2.0f });
  const auto edit = replication::buildComponentEdit(object->getUUID(), transform);
  const auto fullState = stateOf(scene);
  transform->setPosition({ 1.0f, 2.0f, 3.0f });
  transform->setScale({ 1.0f, 1.0f, 1.0f });

  const auto headerBytes = sizeof(uint32_t) + 36 + sizeof(ComponentType);

  // A fresh scene per cut is not needed for the malformed cuts, but the partial ones do write the
  // transform, so each prefix runs against the reset values.
  const auto before = stateOf(scene);
  forEachProperPrefix(edit, [&](const net::Message& prefix, const std::size_t length) {
    transform->setPosition({ 1.0f, 2.0f, 3.0f });
    transform->setRotation({ 0.0f, 0.0f, 0.0f });
    transform->setScale({ 1.0f, 1.0f, 1.0f });

    const auto result = replication::applyComponentEdit(*scene.objectManager, prefix);

    if (length < headerBytes)
    {
      EXPECT_EQ(result, replication::ComponentEditResult::malformedPayload);
      EXPECT_EQ(stateOf(scene), before);
    }
    else
    {
      EXPECT_EQ(result, replication::ComponentEditResult::partiallyApplied);
    }
  });

  transform->setPosition({ 1.0f, 2.0f, 3.0f });
  transform->setRotation({ 0.0f, 0.0f, 0.0f });
  transform->setScale({ 1.0f, 1.0f, 1.0f });
  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, edit),
            replication::ComponentEditResult::applied);
  EXPECT_EQ(stateOf(scene), fullState);
}

TEST(WireTruncationSweep, EveryPrefixOfAScriptEditIsRefusedAndChangesNothing)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Scripted");

  const auto script = std::make_shared<Script>();
  script->setClassName("SweepScript");
  script->setFields(nlohmann::json{ { "speed", 1.0 } });
  object->addComponent(script);

  const auto original = script->getFields();
  script->setFields(nlohmann::json{ { "speed", 4.5 }, { "label", "hello there" } });
  const auto edit = replication::buildComponentEdit(object->getUUID(), script);
  const auto edited = stateOf(scene);
  script->setFields(original);
  const auto before = stateOf(scene);

  const std::size_t bodyStart = sizeof(uint32_t) + 36 + sizeof(ComponentType) + sizeof(uint32_t) +
                               std::string("SweepScript").size();
  expectEveryPrefixRefused(scene, edit, bodyStart, true);
  EXPECT_EQ(stateOf(scene), before);

  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, edit),
            replication::ComponentEditResult::applied);
  EXPECT_EQ(stateOf(scene), edited);
}

TEST(WireTruncationSweep, EveryPrefixOfASceneEditIsNotParsedAndLeavesTheSceneIntact)
{
  const auto scene = makeResidentScene();
  const auto before = stateOf(scene);

  const auto edit = replication::buildBatch({ replication::buildAddObject("Added One"),
                                              replication::buildAddObject("Added Two") });
  const auto payload = edit.dump();

  net::Message message(net::MessageType::sceneEdit);
  for (const char character : payload)
  {
    message.write(static_cast<uint8_t>(character));
  }

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    const auto parsed = replication::parseSceneEditMessage(prefix);
    EXPECT_FALSE(parsed.has_value());

    if (parsed)
    {
      replication::applySceneEdit(*scene.objectManager, *parsed);
    }

    EXPECT_EQ(stateOf(scene), before);
  });

  const auto parsed = replication::parseSceneEditMessage(message);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(replication::applySceneEdit(*scene.objectManager, *parsed), replication::SceneEditResult::applied);
  EXPECT_NE(stateOf(scene), before);
}

TEST(WireTruncationSweep, EveryPrefixOfAnInputStateIsRefusedOrDegradesToNoMouse)
{
  const std::vector<int> keys{ 65, 68, 87 };
  const auto message = packInput(keys);

  const auto full = replication::parseInputState(message);
  ASSERT_TRUE(full.has_value());
  EXPECT_TRUE(full->hasMouse);
  EXPECT_EQ(full->keysPressed, keys);

  // bool + key count, then the key codes, then the key events and the optional mouse block.
  constexpr std::size_t countEnd = sizeof(uint8_t) + sizeof(uint32_t);
  const std::size_t keysEnd = countEnd + keys.size() * sizeof(int32_t);

  forEachProperPrefix(message, [&](const net::Message& prefix, const std::size_t length) {
    if (length < countEnd)
    {
      EXPECT_ANY_THROW(static_cast<void>(replication::parseInputState(prefix)));
      return;
    }

    const auto parsed = replication::parseInputState(prefix);

    if (length < keysEnd)
    {
      EXPECT_FALSE(parsed.has_value());
      return;
    }

    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->keysPressed, keys);
    EXPECT_FALSE(parsed->hasMouse);
  });
}

TEST(WireTruncationSweep, EveryPrefixOfAnInputStateWithAViewKeepsTheMouseAndNeverReportsAHalfView)
{
  const replication::InputView view{ "camera-uuid", 1.0f, 2.0f, 3.0f, 4.0f };
  const auto message = replication::buildInputState({ .focused = true, .mouseX = 10.0f, .mouseY = 20.0f,
                                                      .mouseDeltaX = 1.0f, .mouseDeltaY = -1.0f, .scrollY = 0.5f,
                                                      .buttons = 5, .view = view });

  const auto full = replication::parseInputState(message);
  ASSERT_TRUE(full.has_value());
  ASSERT_TRUE(full->view.has_value());

  // bool + key count + key event count, then the mouse block (five floats and the button byte), then the view
  // block.
  constexpr std::size_t mouseEnd = sizeof(uint8_t) + 2 * sizeof(uint32_t) + 5 * sizeof(float) + sizeof(uint8_t);

  forEachProperPrefix(message, [&](const net::Message& prefix, const std::size_t length) {
    if (length < sizeof(uint8_t) + sizeof(uint32_t))
    {
      return;
    }

    const auto parsed = replication::parseInputState(prefix);

    if (length < mouseEnd)
    {
      ASSERT_TRUE(parsed.has_value());
      EXPECT_FALSE(parsed->hasMouse);
      return;
    }

    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(parsed->hasMouse);
    EXPECT_FALSE(parsed->view.has_value());
  });
}

TEST(WireTruncationSweep, EveryPrefixCuttingIntoTheKeyEventsIsRefused)
{
  const auto message = replication::buildInputState({ .focused = true, .keyEvents = { { 65, true }, { 65, false } } });

  // bool + key count + event count, then two events of five bytes each, then the mouse block.
  constexpr std::size_t eventsStart = sizeof(uint8_t) + 2 * sizeof(uint32_t);
  constexpr std::size_t eventsEnd = eventsStart + 2 * (sizeof(int32_t) + sizeof(uint8_t));

  forEachProperPrefix(message, [&](const net::Message& prefix, const std::size_t length) {
    if (length >= eventsStart && length < eventsEnd)
    {
      EXPECT_FALSE(replication::parseInputState(prefix).has_value());
    }
  });

  ASSERT_TRUE(replication::parseInputState(message).has_value());
}

TEST(WireTruncationSweep, EveryPrefixOfAServerLogIsRefused)
{
  const auto base = std::chrono::system_clock::time_point(std::chrono::milliseconds(1700000000000));

  const std::vector<LogEntry> entries{
    { base, LogLevel::info, LogCategory::server, "Server started" },
    { base + std::chrono::milliseconds(5), LogLevel::warn, LogCategory::script, "A script said something" },
    { base + std::chrono::milliseconds(9), LogLevel::error, LogCategory::net, "" }
  };
  const auto message = net::packServerLog(entries, 7);

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(static_cast<void>(net::unpackServerLog(prefix)));
  });

  const auto batch = net::unpackServerLog(message);
  EXPECT_EQ(batch.dropped, 7u);
  ASSERT_EQ(batch.entries.size(), entries.size());
  EXPECT_EQ(batch.entries[1].message, "A script said something");
  EXPECT_EQ(batch.entries[1].time, entries[1].time);
}

TEST(WireTruncationSweep, EveryPrefixOfAnAddAssetIsRefusedExceptTheOneWithoutADisplayName)
{
  const nlohmann::json asset = {
    { "assetType", "prefab" },
    { "uuid", "44444444-4444-4444-4444-444444444444" },
    { "path", "Block" },
    { "name", "Block" },
    { "className", "" },
    { "body", "{\"name\":\"Block\"}" },
    { "displayName", "Fancy Block" },
    { "skeleton", "55555555-5555-5555-5555-555555555555" }
  };
  const auto message = replication::packAddAsset(asset);

  // displayName and then skeleton were appended after the original six fields, so a payload that stops exactly
  // before either is an older shape and unpacks with it empty.
  const std::size_t withoutSkeleton = message.size() - (sizeof(uint32_t) + std::string(36, '5').size());
  const std::size_t withoutDisplayName = withoutSkeleton - (sizeof(uint32_t) + std::string("Fancy Block").size());

  forEachProperPrefix(message, [&](const net::Message& prefix, const std::size_t length) {
    if (length == withoutDisplayName)
    {
      const auto parsed = replication::unpackAddAsset(prefix);
      EXPECT_EQ(parsed.at("displayName").get<std::string>(), "");
      EXPECT_EQ(parsed.at("skeleton").get<std::string>(), "");
      EXPECT_EQ(parsed.at("body").get<std::string>(), "{\"name\":\"Block\"}");
      return;
    }

    if (length == withoutSkeleton)
    {
      const auto parsed = replication::unpackAddAsset(prefix);
      EXPECT_EQ(parsed.at("displayName").get<std::string>(), "Fancy Block");
      EXPECT_EQ(parsed.at("skeleton").get<std::string>(), "");
      return;
    }

    EXPECT_ANY_THROW(static_cast<void>(replication::unpackAddAsset(prefix)));
  });

  const auto parsed = replication::unpackAddAsset(message);
  EXPECT_EQ(parsed.at("displayName").get<std::string>(), "Fancy Block");
  EXPECT_EQ(parsed.at("uuid").get<std::string>(), "44444444-4444-4444-4444-444444444444");
}

TEST(WireTruncationSweep, EveryPrefixOfARenameAssetIsRefused)
{
  const auto message = replication::packRenameAsset(
    replication::buildRenameAsset(uuidFrom("22222222-2222-2222-2222-222222222222"), "Nicer Wood"));

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(static_cast<void>(replication::unpackRenameAsset(prefix)));
  });

  const auto parsed = replication::unpackRenameAsset(message);
  EXPECT_EQ(parsed.at("displayName").get<std::string>(), "Nicer Wood");
}

TEST(WireTruncationSweep, EveryPrefixOfASetModelSkeletonIsRefused)
{
  const auto message = replication::packSetModelSkeleton(
    replication::buildSetModelSkeleton(uuidFrom("22222222-2222-2222-2222-222222222222"),
                                       uuidFrom("33333333-3333-3333-3333-333333333333")));

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(static_cast<void>(replication::unpackSetModelSkeleton(prefix)));
  });

  const auto parsed = replication::unpackSetModelSkeleton(message);
  EXPECT_EQ(parsed.at("skeleton").get<std::string>(), "33333333-3333-3333-3333-333333333333");
}

TEST(WireTruncationSweep, EveryPrefixOfARemoveAssetIsRefused)
{
  const auto message = replication::packRemoveAsset(
    replication::buildRemoveAsset(uuidFrom("22222222-2222-2222-2222-222222222222")));

  forEachProperPrefix(message, [&](const net::Message& prefix, std::size_t) {
    EXPECT_ANY_THROW(static_cast<void>(replication::unpackRemoveAsset(prefix)));
  });

  const auto parsed = replication::unpackRemoveAsset(message);
  EXPECT_EQ(parsed.at("uuid").get<std::string>(), "22222222-2222-2222-2222-222222222222");
}
