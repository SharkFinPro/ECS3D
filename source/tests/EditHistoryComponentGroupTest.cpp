#include <gtest/gtest.h>

#include "TestScene.h"
#include "Replication.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "EditHistoryFixtures.h"

#include <cstddef>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using namespace editHistoryFixtures;

  constexpr std::size_t objectCount = 150;

  std::vector<std::shared_ptr<Object>> addObjects(const Scene& scene, const std::size_t count)
  {
    std::vector<std::shared_ptr<Object>> objects;
    for (std::size_t i = 0; i < count; ++i)
    {
      objects.push_back(addObject(scene, "Object " + std::to_string(i)));
    }
    return objects;
  }

  // Moves every object to x and returns the commands the Inspector would record for it.
  std::vector<edits::EditCommand> moveAll(const std::vector<std::shared_ptr<Object>>& objects, const float x)
  {
    std::vector<edits::EditCommand> commands;
    for (const auto& object : objects)
    {
      const auto transform = transformOf(object);
      const auto before = transform->serialize();
      transform->setPosition({ x, 0, 0 });
      commands.push_back(edits::EditCommand::componentEdit(object->getUUID(), before, transform->serialize()));
    }
    return commands;
  }

  void applyAll(const ObjectManager& server, const std::vector<net::Message>& messages)
  {
    for (const auto& message : messages)
    {
      ASSERT_EQ(replication::applyComponentEdit(server, message), replication::ComponentEditResult::applied);
    }
  }

  void expectAllAt(const ObjectManager& server, const std::vector<std::shared_ptr<Object>>& objects, const float x)
  {
    for (const auto& object : objects)
    {
      const auto copy = server.getObjectByUUID(object->getUUID());
      ASSERT_NE(copy, nullptr);
      expectNear(fixtures::positionOf(copy), { x, 0, 0 });
    }
  }

  std::string targetOf(const net::Message& message)
  {
    net::MessageReader reader(message);
    return reader.readString();
  }
}

TEST(EditHistoryComponentGroup, AGroupIsOneEntryThatLeavesEarlierOnesUndoable)
{
  auto scene = makeScene();
  const auto objects = addObjects(scene, objectCount);

  edits::EditHistory history;
  for (const float x : { 1.0f, 2.0f, 3.0f })
  {
    history.record(moveAll({ scene.object }, x).front());
  }

  history.recordBatch(moveAll(objects, 5.0f));
  ASSERT_EQ(history.undoDepth(), 4u);

  const auto server = makeScratchCopy(*scene.objectManager);

  const auto undone = history.undo(*server);
  ASSERT_TRUE(undone.ok());
  EXPECT_FALSE(undone.messagePayload.has_value());
  ASSERT_EQ(undone.messagePayloads.size(), objectCount);
  EXPECT_EQ(targetOf(undone.messagePayloads.front()), uuids::to_string(objects.back()->getUUID()));
  EXPECT_EQ(targetOf(undone.messagePayloads.back()), uuids::to_string(objects.front()->getUUID()));
  applyAll(*server, undone.messagePayloads);
  expectAllAt(*server, objects, 0.0f);

  const auto redone = history.redo(*server);
  ASSERT_TRUE(redone.ok());
  ASSERT_EQ(redone.messagePayloads.size(), objectCount);
  EXPECT_EQ(targetOf(redone.messagePayloads.front()), uuids::to_string(objects.front()->getUUID()));
  applyAll(*server, redone.messagePayloads);
  expectAllAt(*server, objects, 5.0f);

  const auto undoneAgain = history.undo(*server);
  ASSERT_TRUE(undoneAgain.ok());
  applyAll(*server, undoneAgain.messagePayloads);

  for (const float x : { 2.0f, 1.0f, 0.0f })
  {
    const auto earlier = history.undo(*server);
    ASSERT_TRUE(earlier.ok());
    applyAll(*server, { *earlier.messagePayload });
    expectAllAt(*server, { scene.object }, x);
  }

  EXPECT_FALSE(history.canUndo());
}

TEST(EditHistoryComponentGroup, OneObjectChangedElsewhereSendsNothing)
{
  auto scene = makeScene();
  const auto objects = addObjects(scene, 3);

  edits::EditHistory history;
  history.recordBatch(moveAll(objects, 5.0f));
  transformOf(objects[1])->setPosition({ 9, 0, 0 });

  const auto outcome = history.undo(*scene.objectManager);

  EXPECT_EQ(outcome.result, edits::HistoryResult::targetChanged);
  EXPECT_EQ(outcome.conflict, objects[1]->getUUID());
  EXPECT_TRUE(outcome.messagePayloads.empty());
  EXPECT_FALSE(outcome.messagePayload.has_value());
  EXPECT_FALSE(history.canRedo());
}

TEST(EditHistoryComponentGroup, ARedoOverAChangedObjectSendsNothing)
{
  auto scene = makeScene();
  const auto objects = addObjects(scene, 3);

  edits::EditHistory history;
  history.recordBatch(moveAll(objects, 5.0f));
  const auto undone = history.undo(*scene.objectManager);
  ASSERT_TRUE(undone.ok());
  applyAll(*scene.objectManager, undone.messagePayloads);
  transformOf(objects[2])->setPosition({ 9, 0, 0 });

  const auto outcome = history.redo(*scene.objectManager);

  EXPECT_EQ(outcome.result, edits::HistoryResult::targetChanged);
  EXPECT_EQ(outcome.conflict, objects[2]->getUUID());
  EXPECT_TRUE(outcome.messagePayloads.empty());
  EXPECT_FALSE(history.canRedo());
}

TEST(EditHistoryComponentGroup, AGroupMixedWithAStructuralCommandIsRefused)
{
  auto scene = makeScene();
  auto commands = moveAll({ scene.object }, 5.0f);
  commands.push_back(edits::EditCommand::renameObject(scene.object->getUUID(), "Object", "Other"));

  edits::EditHistory history;
  const auto position = history.position();

  EXPECT_THROW(history.recordBatch(std::move(commands)), std::invalid_argument);
  EXPECT_EQ(history.undoDepth(), 0u);
  EXPECT_EQ(history.position(), position);
}

TEST(EditHistoryComponentGroup, ASingleCommandIsAPlainEntryAndNoneRecordsNothing)
{
  auto scene = makeScene();

  edits::EditHistory history;
  history.recordBatch({});
  EXPECT_FALSE(history.canUndo());

  history.recordBatch(moveAll({ scene.object }, 5.0f));
  EXPECT_EQ(*history.nextUndoLabel(*scene.objectManager), "Edit Transform");

  const auto outcome = history.undo(*scene.objectManager);
  ASSERT_TRUE(outcome.ok());
  EXPECT_TRUE(outcome.messagePayload.has_value());
  EXPECT_TRUE(outcome.messagePayloads.empty());
}

// Component edits pin no terrain bytes, so even the smallest budget trims nothing.
TEST(EditHistoryComponentGroup, AGroupCountsAsOneEntryAndPinsNoBytes)
{
  auto scene = makeScene();
  const auto objects = addObjects(scene, objectCount);

  edits::EditHistory history{ 1 };
  for (std::size_t i = 0; i + 1 < edits::EditHistory::maxDepth; ++i)
  {
    history.record(moveAll({ scene.object }, static_cast<float>(i)).front());
  }

  history.recordBatch(moveAll(objects, 5.0f));

  EXPECT_EQ(history.undoDepth(), edits::EditHistory::maxDepth);
  EXPECT_EQ(history.pinnedBytes(), 0u);
}

TEST(EditHistoryComponentGroup, LabelNamesTheComponentAndTheObjectCount)
{
  auto scene = makeScene();
  const auto objects = addObjects(scene, objectCount);

  edits::EditHistory history;
  history.recordBatch(moveAll(objects, 5.0f));

  EXPECT_EQ(*history.nextUndoLabel(*scene.objectManager), "Edit Transform on 150 Objects");
}

TEST(EditHistoryComponentGroup, LabelOfDifferingComponentsCountsEdits)
{
  auto scene = makeScene();
  auto commands = moveAll({ scene.object }, 5.0f);
  const nlohmann::json body = { { "type", "RigidBody" } };
  commands.push_back(edits::EditCommand::componentEdit(scene.object->getUUID(), body, body));

  edits::EditHistory history;
  history.recordBatch(std::move(commands));

  EXPECT_EQ(*history.nextUndoLabel(*scene.objectManager), "2 Edits");
}
