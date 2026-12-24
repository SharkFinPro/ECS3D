#include <gtest/gtest.h>

#include "TestScene.h"
#include "ObjectManagerFixtures.h"
#include "Replication.h"
#include "assets/AssetRegistry.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/Transform.h"

#include <glm/vec3.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <uuid.h>
#include <vector>

// A named root uuid fixes the descendants' uuids too, so history entries naming them survive a redo.
namespace {
  using namespace objectManagerFixtures;
  using replication::SceneEditResult;

  uuids::uuid rootA()
  {
    return uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  }

  uuids::uuid rootB()
  {
    return uuids::uuid::from_string("00000000-0000-0000-0000-000000000001").value();
  }

  uuids::uuid prefabId()
  {
    return uuids::uuid::from_string("00000000-0000-0000-0000-0000000000aa").value();
  }

  std::vector<uuids::uuid> subtreeUUIDs(const Scene& scene, const uuids::uuid& root)
  {
    std::vector<uuids::uuid> ids;
    if (const auto object = scene.objectManager->getObjectByUUID(root))
    {
      collectUUIDs(object, ids);
    }

    return ids;
  }

  // The last node of the chain of first children under root.
  std::shared_ptr<Object> deepest(const Scene& scene, const uuids::uuid& root)
  {
    auto object = scene.objectManager->getObjectByUUID(root);
    while (object && !object->getChildren().empty())
    {
      object = object->getChildren().front();
    }

    return object;
  }

  // Records edit as the editor does, then applies it as the server does.
  void performEdit(const Scene& scene, edits::EditHistory& history, const nlohmann::json& edit,
                   const AssetRegistry* registry = nullptr)
  {
    const auto commands = edits::commandsForSceneEdit(edit, *scene.objectManager, registry);
    ASSERT_TRUE(commands.has_value());
    ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, edit, registry), SceneEditResult::applied);
    history.recordBatch(*commands);
  }

  void moveObject(const Scene& scene, edits::EditHistory& history, const std::shared_ptr<Object>& object,
                  const glm::vec3& position)
  {
    const auto transform = fixtures::transformOf(object);
    const auto before = transform->serialize();
    transform->setPosition(position);
    history.record(edits::EditCommand::componentEdit(object->getUUID(), before, transform->serialize()));
  }

  void sendOutcome(const Scene& scene, const edits::HistoryOutcome& outcome, const AssetRegistry* registry)
  {
    ASSERT_TRUE(outcome.ok());
    if (outcome.jsonPayload.has_value())
    {
      ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, *outcome.jsonPayload, registry),
                SceneEditResult::applied);
    }
    else
    {
      ASSERT_TRUE(outcome.messagePayload.has_value());
      replication::applyComponentEdit(*scene.objectManager, *outcome.messagePayload);
    }
  }

  void undoAndRedoAll(const Scene& scene, edits::EditHistory& history, const AssetRegistry* registry = nullptr)
  {
    const auto depth = history.undoDepth();
    for (std::size_t i = 0; i < depth; ++i)
    {
      sendOutcome(scene, history.undo(*scene.objectManager, registry), registry);
    }

    for (std::size_t i = 0; i < depth; ++i)
    {
      sendOutcome(scene, history.redo(*scene.objectManager, registry), registry);
    }
  }

  nlohmann::json bodyNode(const std::string& name, const std::vector<nlohmann::json>& children = {})
  {
    return {
      { "name", name },
      { "components", nlohmann::json::array({ Transform().serialize() }) },
      { "scripts", nlohmann::json::array() },
      { "children", children }
    };
  }

  nlohmann::json withUuid(nlohmann::json node, const std::string& uuid)
  {
    node["uuid"] = uuid;
    return node;
  }
}

TEST(RedoDescendantUuid, AMoveOfADuplicatesChildSurvivesUndoAndRedo)
{
  const auto scene = makeScene();
  const auto source = addObject(scene, "Source");
  addChildObject(scene, "Child", source);

  edits::EditHistory history;
  const auto copyId = rootA();
  performEdit(scene, history, replication::buildDuplicateObject(source->getUUID(), &copyId));
  const auto childId = deepest(scene, copyId)->getUUID();
  moveObject(scene, history, deepest(scene, copyId), { 5, 0, 0 });

  undoAndRedoAll(scene, history);

  const auto child = scene.objectManager->getObjectByUUID(childId);
  ASSERT_NE(child, nullptr);
  EXPECT_EQ(child->getParent()->getUUID(), copyId);
  fixtures::expectNear(fixtures::positionOf(child), { 5, 0, 0 });
}

TEST(RedoDescendantUuid, AMoveOfAPrefabInstancesChildSurvivesUndoAndRedo)
{
  const auto scene = makeScene();
  AssetRegistry registry;
  const auto body = withUuid(bodyNode("Root", { withUuid(bodyNode("Child"), uuids::to_string(rootB())) }),
                             uuids::to_string(prefabId()));
  registry.registerAsset({ .uuid = prefabId(), .type = AssetType::Prefab, .path = "Block", .body = body.dump() });

  edits::EditHistory history;
  const auto instanceId = rootA();
  performEdit(scene, history, replication::buildInstantiatePrefab(prefabId(), nullptr, &instanceId), &registry);
  const auto childId = deepest(scene, instanceId)->getUUID();
  moveObject(scene, history, deepest(scene, instanceId), { 0, 3, 0 });

  undoAndRedoAll(scene, history, &registry);

  const auto child = scene.objectManager->getObjectByUUID(childId);
  ASSERT_NE(child, nullptr);
  fixtures::expectNear(fixtures::positionOf(child), { 0, 3, 0 });
}

TEST(RedoDescendantUuid, AnEditThreeLevelsDownSurvivesUndoAndRedo)
{
  const auto scene = makeScene();
  const auto source = addObject(scene, "Source");
  const auto child = addChildObject(scene, "Child", source);
  const auto grandchild = addChildObject(scene, "Grandchild", child);
  addChildObject(scene, "GreatGrandchild", grandchild);

  edits::EditHistory history;
  const auto copyId = rootA();
  performEdit(scene, history, replication::buildDuplicateObject(source->getUUID(), &copyId));
  const auto ids = subtreeUUIDs(scene, copyId);
  moveObject(scene, history, deepest(scene, copyId), { 0, 0, 7 });

  undoAndRedoAll(scene, history);

  EXPECT_EQ(ids.size(), 4u);
  EXPECT_EQ(subtreeUUIDs(scene, copyId), ids);
  fixtures::expectNear(fixtures::positionOf(deepest(scene, copyId)), { 0, 0, 7 });
}

TEST(RedoDescendantUuid, MissingRepeatedAndUnparseableUuidsStillGiveDistinctStableIds)
{
  const auto scene = makeScene();
  const auto shared = uuids::to_string(rootB());
  const auto body = withUuid(bodyNode("Root", {
    withUuid(bodyNode("A"), shared),
    withUuid(bodyNode("B"), shared),
    bodyNode("Missing", { bodyNode("AlsoMissing") }),
    withUuid(bodyNode("Unparseable"), "not-a-uuid"),
    withUuid(bodyNode("Unparseable"), "not-a-uuid")
  }), shared);

  const auto id = rootA();
  const auto first = scene.objectManager->instantiateUnder(body, nullptr, &id);
  const auto ids = subtreeUUIDs(scene, id);
  scene.objectManager->removeSubtree(first);
  ASSERT_EQ(scene.objectManager->getObjectByUUID(id), nullptr);
  static_cast<void>(scene.objectManager->instantiateUnder(body, nullptr, &id));

  EXPECT_EQ(ids.size(), 7u);
  EXPECT_TRUE(noDuplicateUUIDs(ids));
  EXPECT_EQ(subtreeUUIDs(scene, id), ids);
}

TEST(RedoDescendantUuid, ADerivedIdHeldByALiveObjectIsNotReused)
{
  const auto scene = makeScene();
  const auto source = addObject(scene, "Source");
  addChildObject(scene, "Child", source);

  const auto copyId = rootA();
  scene.objectManager->duplicateObject(source, &copyId);
  const auto moved = deepest(scene, copyId);
  const auto movedId = moved->getUUID();
  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, replication::buildReparentObject(movedId)),
            SceneEditResult::applied);
  scene.objectManager->removeSubtree(scene.objectManager->getObjectByUUID(copyId));

  scene.objectManager->duplicateObject(source, &copyId);

  const auto child = deepest(scene, copyId);
  ASSERT_NE(child->getUUID(), copyId);
  EXPECT_NE(child->getUUID(), movedId);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(movedId), moved);
}

TEST(RedoDescendantUuid, SeparateCopiesShareNoUuid)
{
  const auto scene = makeScene();
  const auto source = addObject(scene, "Source");
  addChildObject(scene, "Child", source);

  const auto first = rootA();
  const auto second = rootB();
  scene.objectManager->duplicateObject(source, &first);
  scene.objectManager->duplicateObject(source, &second);

  ASSERT_EQ(subtreeUUIDs(scene, first).size(), 2u);
  EXPECT_TRUE(disjointUUIDs(subtreeUUIDs(scene, first), subtreeUUIDs(scene, second)));

  scene.objectManager->duplicateObject(source);
  const auto third = scene.objectManager->getObjects().back()->getUUID();
  scene.objectManager->duplicateObject(source);
  const auto fourth = scene.objectManager->getObjects().back()->getUUID();

  ASSERT_EQ(subtreeUUIDs(scene, third).size(), 2u);
  EXPECT_TRUE(disjointUUIDs(subtreeUUIDs(scene, third), subtreeUUIDs(scene, fourth)));
}

TEST(RedoDescendantUuid, AHingeInTheCopyTargetsTheCopysSiblingAfterRedo)
{
  const auto scene = makeScene();
  const auto source = addObject(scene, "Source");
  const auto chassis = addChildObject(scene, "Chassis", source);
  const auto wheel = addChildObject(scene, "Wheel", source);
  const auto joint = std::make_shared<HingeJoint>();
  wheel->addComponent(joint);
  joint->setConnectedObject(chassis->getUUID());

  edits::EditHistory history;
  const auto copyId = rootA();
  performEdit(scene, history, replication::buildDuplicateObject(source->getUUID(), &copyId));
  const auto ids = subtreeUUIDs(scene, copyId);

  undoAndRedoAll(scene, history);

  const auto copy = scene.objectManager->getObjectByUUID(copyId);
  ASSERT_NE(copy, nullptr);
  ASSERT_EQ(copy->getChildren().size(), 2u);
  const auto copyJoint = copy->getChildren()[1]->getComponent<HingeJoint>(ComponentType::hingeJoint);
  ASSERT_NE(copyJoint, nullptr);
  EXPECT_EQ(copyJoint->getConnectedObject(), copy->getChildren()[0]->getUUID());
  EXPECT_EQ(subtreeUUIDs(scene, copyId), ids);
}

TEST(RedoDescendantUuid, AGroupedDuplicateKeepsChildIdsThroughUndoAndRedo)
{
  const auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");
  addChildObject(scene, "AChild", a);
  addChildObject(scene, "BChild", b);

  edits::EditHistory history;
  const auto first = rootA();
  const auto second = rootB();
  performEdit(scene, history, replication::buildBatch({
    replication::buildDuplicateObject(a->getUUID(), &first),
    replication::buildDuplicateObject(b->getUUID(), &second)
  }));
  const auto firstIds = subtreeUUIDs(scene, first);
  const auto secondIds = subtreeUUIDs(scene, second);

  undoAndRedoAll(scene, history);

  EXPECT_EQ(firstIds.size(), 2u);
  EXPECT_EQ(secondIds.size(), 2u);
  EXPECT_EQ(subtreeUUIDs(scene, first), firstIds);
  EXPECT_EQ(subtreeUUIDs(scene, second), secondIds);
}
