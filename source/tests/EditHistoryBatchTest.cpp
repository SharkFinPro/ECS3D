#include <gtest/gtest.h>

#include "TestScene.h"
#include "Replication.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "EditHistoryFixtures.h"

#include <cstddef>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using namespace editHistoryFixtures;

  // Parent P with children D and C, C with its own child G - the fixture the parent+child batch-delete
  // tests share. Everything starts at the identity transform; the tests only check tree shape/order.
  struct ParentAndChild {
    std::shared_ptr<Object> p;
    std::shared_ptr<Object> d;
    std::shared_ptr<Object> c;
    std::shared_ptr<Object> g;
  };

  ParentAndChild buildParentAndChild(Scene& scene)
  {
    ParentAndChild tree;
    tree.p = scene.object;
    tree.d = addChildObject(scene, "D", tree.p);
    tree.c = addChildObject(scene, "C", tree.p);
    tree.g = addChildObject(scene, "G", tree.c);
    return tree;
  }

  // Undo rebuilds a removed object as a new instance under its original uuid, so the tree is compared by
  // uuid rather than by pointer.
  std::vector<uuids::uuid> uuidsOf(const std::vector<std::shared_ptr<Object>>& objects)
  {
    std::vector<uuids::uuid> result;
    for (const auto& object : objects)
    {
      result.push_back(object->getUUID());
    }
    return result;
  }
}

// --- Recording and undoing/redoing a grouped batch delete of a parent and its own child together.

TEST(EditHistoryBatch, RecordAndUndoAndRedoADeleteOfAParentAndItsOwnChild)
{
  auto scene = makeScene();
  const auto tree = buildParentAndChild(scene);

  // Selection order [P, C]: P first, then C added to the selection - the shape ObjectGUIManager's
  // performDelete sends.
  const auto batch = replication::buildBatch({
    replication::buildRemoveObject(tree.p->getUUID()),
    replication::buildRemoveObject(tree.c->getUUID())
  });

  // Derived from the pre-batch view, simulating the batch on a scratch copy as it goes - see
  // RecordEdits.h's commandsForSceneEdit.
  const auto commands = edits::commandsForSceneEdit(batch, *scene.objectManager);
  ASSERT_TRUE(commands.has_value());
  ASSERT_EQ(commands->size(), 2u);

  // Applied to the live scene exactly as the server would: P is removed (D and C promoted to root), then
  // C is removed (G promoted to root in turn).
  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, batch), replication::SceneEditResult::applied);
  ASSERT_EQ(uuidsOf(scene.objectManager->getObjects()),
            (std::vector<uuids::uuid>{ tree.d->getUUID(), tree.g->getUUID() }));
  ASSERT_EQ(scene.objectManager->getObjectByUUID(tree.p->getUUID()), nullptr);
  ASSERT_EQ(scene.objectManager->getObjectByUUID(tree.c->getUUID()), nullptr);

  edits::EditHistory history;
  history.recordBatch(*commands);
  EXPECT_EQ(history.undoDepth(), 1u); // one entry, not two, for the two commands

  const auto undoOutcome = history.undo(*scene.objectManager);
  ASSERT_TRUE(undoOutcome.ok());
  ASSERT_TRUE(undoOutcome.jsonPayload.has_value());
  EXPECT_EQ(undoOutcome.jsonPayload->at("op"), "batch"); // one sceneEdit, not two round trips
  EXPECT_EQ(history.undoDepth(), 0u);
  EXPECT_EQ(history.redoDepth(), 1u);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, *undoOutcome.jsonPayload),
            replication::SceneEditResult::applied);

  // P is back with its original uuid, at the scene root, with D and C restored as its children (in their
  // original order) and G restored under C.
  ASSERT_EQ(uuidsOf(scene.objectManager->getObjects()), (std::vector<uuids::uuid>{ tree.p->getUUID() }));
  const auto restoredP = scene.objectManager->getObjectByUUID(tree.p->getUUID());
  ASSERT_NE(restoredP, nullptr);
  EXPECT_EQ(uuidsOf(restoredP->getChildren()), (std::vector<uuids::uuid>{ tree.d->getUUID(), tree.c->getUUID() }));
  const auto restoredC = scene.objectManager->getObjectByUUID(tree.c->getUUID());
  ASSERT_NE(restoredC, nullptr);
  EXPECT_EQ(uuidsOf(restoredC->getChildren()), (std::vector<uuids::uuid>{ tree.g->getUUID() }));
  EXPECT_NE(scene.objectManager->getObjectByUUID(tree.g->getUUID()), nullptr);

  // Redo: one sceneEdit batch reapplies both removals, leaving G and D promoted exactly as the original
  // batch did.
  const auto redoOutcome = history.redo(*scene.objectManager);
  ASSERT_TRUE(redoOutcome.ok());
  ASSERT_TRUE(redoOutcome.jsonPayload.has_value());
  EXPECT_EQ(redoOutcome.jsonPayload->at("op"), "batch");
  EXPECT_EQ(history.undoDepth(), 1u);
  EXPECT_EQ(history.redoDepth(), 0u);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, *redoOutcome.jsonPayload),
            replication::SceneEditResult::applied);
  EXPECT_EQ(uuidsOf(scene.objectManager->getObjects()),
            (std::vector<uuids::uuid>{ tree.d->getUUID(), tree.g->getUUID() }));
  EXPECT_EQ(scene.objectManager->getObjectByUUID(tree.p->getUUID()), nullptr);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(tree.c->getUUID()), nullptr);
}

TEST(EditHistoryBatch, RecordAndUndoAndRedoABatchDuplicateOfTwoObjects)
{
  auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");

  const auto duplicateA = someOtherUUID();
  const auto duplicateB = anotherUUID();
  const auto batch = replication::buildBatch({
    replication::buildDuplicateObject(a->getUUID(), &duplicateA),
    replication::buildDuplicateObject(b->getUUID(), &duplicateB)
  });

  const auto commands = edits::commandsForSceneEdit(batch, *scene.objectManager);
  ASSERT_TRUE(commands.has_value());
  ASSERT_EQ(commands->size(), 2u);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, batch), replication::SceneEditResult::applied);
  ASSERT_NE(scene.objectManager->getObjectByUUID(duplicateA), nullptr);
  ASSERT_NE(scene.objectManager->getObjectByUUID(duplicateB), nullptr);

  edits::EditHistory history;
  history.recordBatch(*commands);
  EXPECT_EQ(history.undoDepth(), 1u);
  EXPECT_EQ(*history.nextUndoLabel(*scene.objectManager), "Duplicate 2 Objects");

  const auto undoOutcome = history.undo(*scene.objectManager);
  ASSERT_TRUE(undoOutcome.ok());
  EXPECT_EQ(replication::applySceneEdit(*scene.objectManager, *undoOutcome.jsonPayload),
            replication::SceneEditResult::applied);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(duplicateA), nullptr);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(duplicateB), nullptr);
  // The originals are untouched - a batch duplicate only ever removes/creates the copies.
  EXPECT_NE(scene.objectManager->getObjectByUUID(a->getUUID()), nullptr);
  EXPECT_NE(scene.objectManager->getObjectByUUID(b->getUUID()), nullptr);

  EXPECT_EQ(*history.nextRedoLabel(*scene.objectManager), "Duplicate 2 Objects");
  const auto redoOutcome = history.redo(*scene.objectManager);
  ASSERT_TRUE(redoOutcome.ok());
  EXPECT_EQ(replication::applySceneEdit(*scene.objectManager, *redoOutcome.jsonPayload),
            replication::SceneEditResult::applied);
  EXPECT_NE(scene.objectManager->getObjectByUUID(duplicateA), nullptr);
  EXPECT_NE(scene.objectManager->getObjectByUUID(duplicateB), nullptr);
}

TEST(EditHistoryBatch, LabelIsDeleteNObjectsForAnAllRemoveObjectGroup)
{
  auto scene = makeScene();
  const auto tree = buildParentAndChild(scene);

  const auto batch = replication::buildBatch({
    replication::buildRemoveObject(tree.p->getUUID()),
    replication::buildRemoveObject(tree.c->getUUID())
  });

  const auto commands = edits::commandsForSceneEdit(batch, *scene.objectManager);
  ASSERT_TRUE(commands.has_value());

  edits::EditHistory history;
  history.recordBatch(*commands);

  EXPECT_EQ(*history.nextUndoLabel(*scene.objectManager), "Delete 2 Objects");
}

// A single-command group behaves exactly like record(): no scratch copy, no batch wrapping, so the
// payload it sends is unchanged from before recordBatch existed.
TEST(EditHistoryBatch, ASingleCommandGroupBehavesExactlyLikeRecord)
{
  auto scene = makeScene();
  const auto child = addObject(scene, "Child");

  edits::EditHistory history;
  history.recordBatch({ edits::EditCommand::removeObject(child->getUUID(), std::nullopt, 1,
                                                          child->serialize()) });

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, replication::buildRemoveObject(child->getUUID())),
            replication::SceneEditResult::applied);

  const auto undoOutcome = history.undo(*scene.objectManager);
  ASSERT_TRUE(undoOutcome.ok());
  ASSERT_TRUE(undoOutcome.jsonPayload.has_value());
  EXPECT_EQ(undoOutcome.jsonPayload->at("op"), "restoreObject"); // not wrapped in a "batch" op
  EXPECT_EQ(replication::applySceneEdit(*scene.objectManager, *undoOutcome.jsonPayload),
            replication::SceneEditResult::applied);
  EXPECT_NE(scene.objectManager->getObjectByUUID(child->getUUID()), nullptr);
}

TEST(EditHistoryBatch, RecordBatchWithNoCommandsIsIgnored)
{
  edits::EditHistory history;
  history.recordBatch({});
  EXPECT_FALSE(history.canUndo());
}

TEST(EditHistoryBatch, RecordBatchRefusesAMixOfPayloadForms)
{
  auto scene = makeScene();
  const auto transform = transformOf(scene.object);
  const auto before = transform->serialize();
  transform->setPosition({ 1, 0, 0 });
  const auto after = transform->serialize();

  edits::EditHistory history;
  EXPECT_THROW(history.recordBatch({
    edits::EditCommand::componentEdit(scene.object->getUUID(), before, after), // networkMessage form
    edits::EditCommand::renameObject(scene.object->getUUID(), "Object", "Renamed") // sceneEdit form
  }), std::invalid_argument);
}

// After a batch is recorded, one of its targets is removed out from under it before undo runs - the whole
// grouped entry refuses (nothing is sent) rather than undoing only part of the group.
TEST(EditHistoryBatch, UndoOfABatchRefusesWhenOneTargetIsGoneAndSendsNothing)
{
  auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");

  const auto duplicateA = someOtherUUID();
  const auto duplicateB = anotherUUID();
  const auto batch = replication::buildBatch({
    replication::buildDuplicateObject(a->getUUID(), &duplicateA),
    replication::buildDuplicateObject(b->getUUID(), &duplicateB)
  });

  const auto commands = edits::commandsForSceneEdit(batch, *scene.objectManager);
  ASSERT_TRUE(commands.has_value());

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, batch), replication::SceneEditResult::applied);

  edits::EditHistory history;
  history.recordBatch(*commands);

  // Something else deletes the first-recorded duplicate's whole subtree before undo runs.
  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, replication::buildRemoveSubtree(duplicateA)),
            replication::SceneEditResult::applied);
  ASSERT_EQ(scene.objectManager->getObjectByUUID(duplicateA), nullptr);
  ASSERT_NE(scene.objectManager->getObjectByUUID(duplicateB), nullptr);

  const auto outcome = history.undo(*scene.objectManager);
  EXPECT_FALSE(outcome.ok());
  EXPECT_FALSE(outcome.jsonPayload.has_value());
  EXPECT_FALSE(history.canUndo());

  // Untouched by the refused undo: the surviving duplicate is still there.
  EXPECT_NE(scene.objectManager->getObjectByUUID(duplicateB), nullptr);
}

// An empty group is not an edit, so unlike a real record() it must not discard the redo path either.
TEST(EditHistoryBatch, AnEmptyGroupLeavesTheRedoStackAlone)
{
  auto scene = makeScene();

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
              replication::buildRenameObject(scene.object->getUUID(), "Renamed")),
            replication::SceneEditResult::applied);

  edits::EditHistory history;
  history.record(edits::EditCommand::renameObject(scene.object->getUUID(), "Object", "Renamed"));

  const auto undoOutcome = history.undo(*scene.objectManager);
  ASSERT_TRUE(undoOutcome.ok());
  ASSERT_EQ(history.redoDepth(), 1u);

  history.recordBatch({});
  EXPECT_EQ(history.redoDepth(), 1u);
  EXPECT_EQ(history.undoDepth(), 0u);

  // Positive control: a one-command group is a real record and does clear the redo stack.
  history.recordBatch({ edits::EditCommand::renameObject(scene.object->getUUID(), "Object", "Other") });
  EXPECT_EQ(history.redoDepth(), 0u);
  EXPECT_EQ(history.undoDepth(), 1u);
}

TEST(EditHistoryBatch, ClearDropsGroupedEntriesAndLabelsFromBothStacks)
{
  auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
              replication::buildBatch({ replication::buildRenameObject(a->getUUID(), "A2"),
                                        replication::buildRenameObject(b->getUUID(), "B2") })),
            replication::SceneEditResult::applied);

  edits::EditHistory history;
  history.recordBatch({ edits::EditCommand::renameObject(a->getUUID(), "A", "A2"),
                        edits::EditCommand::renameObject(b->getUUID(), "B", "B2") });

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
              replication::buildRenameObject(scene.object->getUUID(), "Renamed")),
            replication::SceneEditResult::applied);
  history.record(edits::EditCommand::renameObject(scene.object->getUUID(), "Object", "Renamed"));

  ASSERT_TRUE(history.undo(*scene.objectManager).ok());
  ASSERT_EQ(history.undoDepth(), 1u);
  ASSERT_EQ(history.redoDepth(), 1u);
  ASSERT_EQ(*history.nextUndoLabel(*scene.objectManager), "2 Edits");

  history.clear();

  EXPECT_EQ(history.undoDepth(), 0u);
  EXPECT_EQ(history.redoDepth(), 0u);
  EXPECT_FALSE(history.nextUndoLabel(*scene.objectManager).has_value());
  EXPECT_FALSE(history.nextRedoLabel(*scene.objectManager).has_value());
  EXPECT_FALSE(history.nextUndoKind().has_value());
  EXPECT_FALSE(history.nextRedoKind().has_value());
}

// The multi-command path does its own redo clearing; the one-command positive control above goes through
// record() instead.
TEST(EditHistoryBatch, AMultiCommandGroupClearsTheRedoStack)
{
  auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
              replication::buildRenameObject(scene.object->getUUID(), "Renamed")),
            replication::SceneEditResult::applied);

  edits::EditHistory history;
  history.record(edits::EditCommand::renameObject(scene.object->getUUID(), "Object", "Renamed"));
  ASSERT_TRUE(history.undo(*scene.objectManager).ok());
  ASSERT_EQ(history.redoDepth(), 1u);
  ASSERT_EQ(history.undoDepth(), 0u);

  history.recordBatch({ edits::EditCommand::renameObject(a->getUUID(), "A", "A2"),
                        edits::EditCommand::renameObject(b->getUUID(), "B", "B2") });

  EXPECT_EQ(history.redoDepth(), 0u);
  EXPECT_EQ(history.undoDepth(), 1u);
}

TEST(EditHistoryBatch, TheDepthCapCountsGroupedEntriesAsOneEach)
{
  auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");

  edits::EditHistory history;
  const auto group = [&] {
    history.recordBatch({ edits::EditCommand::renameObject(a->getUUID(), "A", "A2"),
                          edits::EditCommand::renameObject(b->getUUID(), "B", "B2") });
  };

  for (std::size_t i = 0; i < edits::EditHistory::maxDepth; ++i)
  {
    group();
  }
  EXPECT_EQ(history.undoDepth(), edits::EditHistory::maxDepth);

  group();
  EXPECT_EQ(history.undoDepth(), edits::EditHistory::maxDepth);
}

// The "Delete N Objects" and "Duplicate N Objects" labels need every command in the group to agree; one
// stray kind falls back to the generic count.
TEST(EditHistoryBatch, AMixedGroupIsLabelledAsGenericEdits)
{
  auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");

  const auto removeA = edits::EditCommand::removeObject(a->getUUID(), std::nullopt, 1, a->serialize());
  const auto renameB = edits::EditCommand::renameObject(b->getUUID(), "B", "B2");
  const auto duplicateB = edits::EditCommand::duplicateObject(b->getUUID(), someOtherUUID(), std::nullopt, 3);

  edits::EditHistory removeAndRename;
  removeAndRename.recordBatch({ removeA, renameB });
  EXPECT_EQ(*removeAndRename.nextUndoLabel(*scene.objectManager), "2 Edits");

  edits::EditHistory duplicateAndRename;
  duplicateAndRename.recordBatch({ duplicateB, renameB });
  EXPECT_EQ(*duplicateAndRename.nextUndoLabel(*scene.objectManager), "2 Edits");

  edits::EditHistory removeAndDuplicate;
  removeAndDuplicate.recordBatch({ removeA, duplicateB });
  EXPECT_EQ(*removeAndDuplicate.nextUndoLabel(*scene.objectManager), "2 Edits");
}

// A group's kind is the last command's, on either stack.
TEST(EditHistoryBatch, AGroupsKindIsItsLastCommandsKindOnBothStacks)
{
  auto scene = makeScene();
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");
  const auto duplicateUUID = someOtherUUID();

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, replication::buildRenameObject(a->getUUID(), "A2")),
            replication::SceneEditResult::applied);
  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
              replication::buildDuplicateObject(b->getUUID(), &duplicateUUID)),
            replication::SceneEditResult::applied);

  edits::EditHistory history;
  history.recordBatch({ edits::EditCommand::renameObject(a->getUUID(), "A", "A2"),
                        edits::EditCommand::duplicateObject(b->getUUID(), duplicateUUID, std::nullopt, 3) });

  ASSERT_TRUE(history.nextUndoKind().has_value());
  EXPECT_EQ(*history.nextUndoKind(), edits::CommandKind::duplicateObject);

  ASSERT_TRUE(history.undo(*scene.objectManager).ok());
  ASSERT_TRUE(history.nextRedoKind().has_value());
  EXPECT_EQ(*history.nextRedoKind(), edits::CommandKind::duplicateObject);
}

// Asset commands group together, renames and terrains aside, and never with scene edits.
TEST(EditHistoryBatch, AnAssetGroupTakesReplacesAndSkeletonChangesButNoTerrainOrSceneEdit)
{
  auto scene = makeScene();
  const auto model = someOtherUUID();
  const auto replace = [](const AssetType type) {
    return edits::EditCommand::replaceAsset(anotherUUID(), type, "a", "", "{}", "a", "", "{ }");
  };
  const auto setSkeleton = edits::EditCommand::setModelSkeleton(model, {}, anotherUUID());

  for (const auto& other : { replace(AssetType::Terrain),
                             edits::EditCommand::renameAsset(model, "", "Stone"),
                             edits::EditCommand::renameObject(scene.object->getUUID(), "Object", "B") })
  {
    edits::EditHistory history;
    EXPECT_THROW(history.recordBatch({ setSkeleton, other }), std::invalid_argument);
    EXPECT_FALSE(history.canUndo());
  }

  edits::EditHistory history;
  history.recordBatch({ setSkeleton, replace(AssetType::Skeleton) });
  EXPECT_TRUE(history.canUndo());
}

// A group of asset commands is named after its last command on a model, else on a skeleton, else its last.
TEST(EditHistoryBatch, AnAssetGroupIsNamedAfterItsModelThenItsSkeleton)
{
  auto scene = makeScene();
  const auto add = [](const AssetType type, const std::string& path) {
    return edits::EditCommand::addAsset(someOtherUUID(), type, path, "", "");
  };
  const auto model = add(AssetType::Model, "models/rock.glb");
  const auto skeleton = add(AssetType::Skeleton, "11111111-1111-4111-8111-111111111111/skeleton");
  const auto clip = add(AssetType::AnimationClip, "11111111-1111-4111-8111-111111111111/walk");
  const auto labelOf = [&](std::vector<edits::EditCommand> commands) {
    edits::EditHistory history;
    history.recordBatch(std::move(commands));
    return history.nextUndoLabel(*scene.objectManager).value_or("");
  };

  EXPECT_EQ(labelOf({ model, skeleton, clip }), "Add Asset rock.glb");
  EXPECT_EQ(labelOf({ skeleton, clip }), "Add Asset Skeleton 11111111");
  EXPECT_EQ(labelOf({ clip, add(AssetType::Texture, "a.png") }), "Add Asset a.png");
}
