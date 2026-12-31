#include "EditHistoryFixtures.h"
#include "edits/RecordEdits.h"

#include <nlohmann/json.hpp>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace editHistoryFixtures;
  using edits::HistoryResult;

  // A subtree as a clipboard would hold it: serialized from another scene, so its uuids are fresh here.
  nlohmann::json clipboardBody(const std::string& name)
  {
    const fixtures::Scene source;
    const auto root = addObject(source, name);
    const auto child = addChildObject(source, name + " Child", root);
    addChildObject(source, name + " Grandchild", child);
    return root->serialize();
  }

  uuids::uuid uuidOfNode(const nlohmann::json& node)
  {
    return uuids::uuid::from_string(node.at("uuid").get<std::string>()).value();
  }

  uuids::uuid childUUIDOf(const nlohmann::json& body)
  {
    return uuidOfNode(body.at("children").at(0));
  }

  void applyEdit(const Scene& scene, const nlohmann::json& edit)
  {
    ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, edit), replication::SceneEditResult::applied);
  }

  // Records an edit the way the editor does, against the view before it lands, then lands it.
  void send(const Scene& scene, edits::EditHistory& history, const nlohmann::json& edit)
  {
    auto commands = edits::commandsForSceneEdit(edit, *scene.objectManager);
    ASSERT_TRUE(commands.has_value());
    history.recordBatch(std::move(*commands));
    applyEdit(scene, edit);
  }

  void undoStep(const Scene& scene, edits::EditHistory& history)
  {
    const auto outcome = history.undo(*scene.objectManager);
    ASSERT_TRUE(outcome.ok());
    applyEdit(scene, *outcome.jsonPayload);
  }

  void redoStep(const Scene& scene, edits::EditHistory& history)
  {
    const auto outcome = history.redo(*scene.objectManager);
    ASSERT_TRUE(outcome.ok());
    applyEdit(scene, *outcome.jsonPayload);
  }

  nlohmann::json rootsOf(const Scene& scene)
  {
    nlohmann::json roots = nlohmann::json::array();
    for (const auto& object : scene.objectManager->getObjects())
    {
      roots.push_back(object->serialize());
    }
    return roots;
  }

  bool isLive(const Scene& scene, const uuids::uuid& uuid)
  {
    return scene.objectManager->getObjectByUUID(uuid) != nullptr;
  }

  void expectSubtreeLive(const Scene& scene, const nlohmann::json& node, const bool live)
  {
    EXPECT_EQ(isLive(scene, uuidOfNode(node)), live);
    for (const auto& child : node.value("children", nlohmann::json::array()))
    {
      expectSubtreeLive(scene, child, live);
    }
  }

  // Parent holding three children, the middle one with a child of its own.
  struct Family {
    std::shared_ptr<Object> parent;
    std::shared_ptr<Object> target;
  };

  Family addFamily(const Scene& scene)
  {
    Family family;
    family.parent = addObject(scene, "Parent");
    addChildObject(scene, "Before", family.parent);
    family.target = addChildObject(scene, "Target", family.parent);
    addChildObject(scene, "Target Child", family.target);
    addChildObject(scene, "After", family.parent);
    return family;
  }
}

TEST(EditHistorySubtree, UndoingAPasteRemovesTheSubtreeAndRedoRestoresIt)
{
  const auto scene = makeScene();
  const auto family = addFamily(scene);
  const auto parentUUID = family.parent->getUUID();
  const auto body = clipboardBody("Pasted");
  edits::EditHistory history;
  const auto before = rootsOf(scene);
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRestoreObject(body, &parentUUID, 1)));
  const auto after = rootsOf(scene);
  ASSERT_NE(after, before);
  EXPECT_EQ(family.parent->getChildren().at(1)->getUUID(), uuidOfNode(body));
  EXPECT_EQ(history.nextUndoLabel(*scene.objectManager, nullptr), "Paste Pasted");

  ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), before);
  expectSubtreeLive(scene, body, false);

  ASSERT_NO_FATAL_FAILURE(redoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), after);
  expectSubtreeLive(scene, body, true);
}

TEST(EditHistorySubtree, UndoingACutBringsTheWholeSubtreeBackAndRedoRemovesItAgain)
{
  const auto scene = makeScene();
  const auto family = addFamily(scene);
  const auto body = family.target->serialize();
  edits::EditHistory history;
  const auto before = rootsOf(scene);
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRemoveSubtree(family.target->getUUID())));
  const auto after = rootsOf(scene);
  EXPECT_EQ(family.parent->getChildren().size(), 2u);
  EXPECT_EQ(history.nextUndoLabel(*scene.objectManager, nullptr), "Cut Target");

  ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), before);

  ASSERT_NO_FATAL_FAILURE(redoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), after);
  expectSubtreeLive(scene, body, false);
  // A removeObject would have left the child behind under the parent.
  EXPECT_EQ(family.parent->getChildren().size(), 2u);
}

TEST(EditHistorySubtree, ABatchOfPastesIsOneEntry)
{
  const auto scene = makeScene();
  const auto first = clipboardBody("First");
  const auto second = clipboardBody("Second");
  edits::EditHistory history;
  const auto before = rootsOf(scene);
  ASSERT_NO_FATAL_FAILURE(send(scene, history,
                               replication::buildBatch({ replication::buildRestoreObject(first, nullptr, 0),
                                                         replication::buildRestoreObject(second, nullptr, 2) })));
  const auto after = rootsOf(scene);
  ASSERT_EQ(history.undoDepth(), 1u);
  EXPECT_EQ(history.nextUndoLabel(*scene.objectManager, nullptr), "Paste 2 Objects");

  ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), before);
  EXPECT_FALSE(history.canUndo());

  ASSERT_NO_FATAL_FAILURE(redoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), after);
}

TEST(EditHistorySubtree, ABatchOfCutsIsOneEntry)
{
  const auto scene = makeScene();
  const auto first = addFamily(scene);
  const auto second = addObject(scene, "Second");
  addObject(scene, "Last");
  edits::EditHistory history;
  const auto before = rootsOf(scene);
  ASSERT_NO_FATAL_FAILURE(
    send(scene, history, replication::buildBatch({ replication::buildRemoveSubtree(first.parent->getUUID()),
                                                   replication::buildRemoveSubtree(second->getUUID()) })));
  const auto after = rootsOf(scene);
  ASSERT_EQ(after.size(), 2u);
  ASSERT_EQ(history.undoDepth(), 1u);
  EXPECT_EQ(history.nextUndoLabel(*scene.objectManager, nullptr), "Cut 2 Objects");

  ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), before);
  EXPECT_FALSE(history.canUndo());

  ASSERT_NO_FATAL_FAILURE(redoStep(scene, history));
  EXPECT_EQ(rootsOf(scene), after);
}

TEST(EditHistorySubtree, RedoingAPasteIsRefusedWithoutItsParent)
{
  for (const bool gone : { false, true })
  {
    SCOPED_TRACE(gone);
    const auto scene = makeScene();
    const auto parentUUID = scene.object->getUUID();
    edits::EditHistory history;
    ASSERT_NO_FATAL_FAILURE(
      send(scene, history, replication::buildRestoreObject(clipboardBody("Pasted"), &parentUUID, 0)));
    ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
    if (gone)
    {
      scene.objectManager->removeSubtree(scene.object);
    }

    const auto outcome = history.redo(*scene.objectManager);
    EXPECT_EQ(outcome.result, gone ? HistoryResult::targetMissing : HistoryResult::applied);
    if (gone)
    {
      EXPECT_EQ(outcome.conflict, parentUUID);
    }
  }
}

TEST(EditHistorySubtree, RedoingAPasteIsRefusedWhileOneOfItsUUIDsIsInUse)
{
  for (const bool taken : { false, true })
  {
    SCOPED_TRACE(taken);
    const auto scene = makeScene();
    const auto body = clipboardBody("Pasted");
    edits::EditHistory history;
    ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRestoreObject(body, nullptr, 0)));
    ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
    if (taken)
    {
      ASSERT_NO_FATAL_FAILURE(
        applyEdit(scene, replication::buildRestoreObject(body.at("children").at(0), nullptr, 0)));
    }

    const auto outcome = history.redo(*scene.objectManager);
    EXPECT_EQ(outcome.result, taken ? HistoryResult::targetChanged : HistoryResult::applied);
    if (taken)
    {
      EXPECT_EQ(outcome.conflict, childUUIDOf(body));
    }
  }
}

TEST(EditHistorySubtree, UndoingACutIsRefusedWithoutItsParent)
{
  for (const bool gone : { false, true })
  {
    SCOPED_TRACE(gone);
    const auto scene = makeScene();
    const auto family = addFamily(scene);
    edits::EditHistory history;
    ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRemoveSubtree(family.target->getUUID())));
    if (gone)
    {
      scene.objectManager->removeSubtree(family.parent);
    }

    const auto outcome = history.undo(*scene.objectManager);
    EXPECT_EQ(outcome.result, gone ? HistoryResult::targetMissing : HistoryResult::applied);
    if (gone)
    {
      EXPECT_EQ(outcome.conflict, family.parent->getUUID());
    }
  }
}

TEST(EditHistorySubtree, RemovingIsRefusedWhenTheRootIsNotWhereItWasRecorded)
{
  const auto scene = makeScene();
  const auto family = addFamily(scene);
  const auto targetUUID = family.target->getUUID();
  edits::EditHistory history;
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRemoveSubtree(targetUUID)));
  ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, replication::buildReparentObject(targetUUID)));
  const auto redone = history.redo(*scene.objectManager);
  EXPECT_EQ(redone.result, HistoryResult::targetChanged);
  EXPECT_EQ(redone.conflict, targetUUID);

  const auto body = clipboardBody("Pasted");
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRestoreObject(body, nullptr, 0)));
  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, replication::buildRemoveSubtree(uuidOfNode(body))));
  const auto undone = history.undo(*scene.objectManager);
  EXPECT_EQ(undone.result, HistoryResult::targetMissing);
  EXPECT_EQ(undone.conflict, uuidOfNode(body));
}

TEST(EditHistorySubtree, RedoingACutIsRefusedOnceSomethingWasAddedInsideIt)
{
  // Added under the root, added deeper down, or nothing added at all.
  for (const int depth : { 0, 1, -1 })
  {
    SCOPED_TRACE(depth);
    const auto scene = makeScene();
    const auto family = addFamily(scene);
    const auto targetUUID = family.target->getUUID();
    const auto childUUID = family.target->getChildren().at(0)->getUUID();
    edits::EditHistory history;
    ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRemoveSubtree(targetUUID)));
    ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));

    const auto added = someOtherUUID();
    if (depth >= 0)
    {
      const auto& under = depth == 0 ? targetUUID : childUUID;
      ASSERT_NO_FATAL_FAILURE(applyEdit(scene, replication::buildAddObject("Added", &under, &added)));
    }

    const auto outcome = history.redo(*scene.objectManager);
    EXPECT_EQ(outcome.result, depth >= 0 ? HistoryResult::targetChanged : HistoryResult::applied);
    if (depth >= 0)
    {
      EXPECT_EQ(outcome.conflict, added);
      EXPECT_TRUE(isLive(scene, added));
      EXPECT_TRUE(isLive(scene, targetUUID));
    }
  }
}

TEST(EditHistorySubtree, RedoingACutIsRefusedOnceARecordedObjectHasMovedOut)
{
  for (const bool moved : { false, true })
  {
    SCOPED_TRACE(moved);
    const auto scene = makeScene();
    const auto family = addFamily(scene);
    const auto targetUUID = family.target->getUUID();
    const auto childUUID = family.target->getChildren().at(0)->getUUID();
    edits::EditHistory history;
    ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRemoveSubtree(targetUUID)));
    ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
    if (moved)
    {
      ASSERT_NO_FATAL_FAILURE(applyEdit(scene, replication::buildReparentObject(childUUID)));
    }

    const auto outcome = history.redo(*scene.objectManager);
    EXPECT_EQ(outcome.result, moved ? HistoryResult::targetChanged : HistoryResult::applied);
    if (moved)
    {
      EXPECT_EQ(outcome.conflict, childUUID);
      EXPECT_TRUE(isLive(scene, childUUID));
      EXPECT_TRUE(isLive(scene, targetUUID));
    }
  }
}

TEST(EditHistorySubtree, RedoingACutGoesThroughWithPartOfItGoneOrChanged)
{
  const auto scene = makeScene();
  const auto family = addFamily(scene);
  const auto targetUUID = family.target->getUUID();
  const auto childUUID = family.target->getChildren().at(0)->getUUID();
  edits::EditHistory history;
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRemoveSubtree(targetUUID)));
  ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, replication::buildRenameObject(targetUUID, "Renamed")));
  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, replication::buildRemoveSubtree(childUUID)));

  ASSERT_NO_FATAL_FAILURE(redoStep(scene, history));
  EXPECT_FALSE(isLive(scene, targetUUID));
}

TEST(EditHistorySubtree, OnlyAFaithfulPasteOrCutIsRecorded)
{
  const auto scene = makeScene();
  const auto body = clipboardBody("Pasted");
  const auto good = replication::buildRestoreObject(body, nullptr, 0);
  const auto record = [&scene](const nlohmann::json& edit) {
    return edits::commandForSceneEdit(edit, *scene.objectManager);
  };
  const auto with = [&good](const std::string& pointer, const nlohmann::json& value) {
    auto edit = good;
    edit[nlohmann::json::json_pointer(pointer)] = value;
    return edit;
  };
  const auto without = [&good](const std::string& field) {
    auto edit = good;
    edit.erase(field);
    return edit;
  };

  ASSERT_TRUE(record(good).has_value());
  EXPECT_EQ(record(good)->kind(), edits::CommandKind::pasteObject);
  EXPECT_FALSE(record(without("body")).has_value());
  EXPECT_FALSE(record(with("/body", "not an object")).has_value());
  EXPECT_FALSE(record(with("/body/uuid", 5)).has_value());
  EXPECT_FALSE(record(with("/body/uuid", "not a uuid")).has_value());
  EXPECT_FALSE(record(with("/body/uuid", uuids::to_string(uuids::uuid{}))).has_value());
  EXPECT_FALSE(record(with("/body/children", "not an array")).has_value());
  EXPECT_FALSE(record(with("/body/children/0/uuid", 5)).has_value());
  EXPECT_FALSE(record(without("index")).has_value());
  EXPECT_FALSE(record(with("/index", -1)).has_value());
  EXPECT_FALSE(record(with("/index", "0")).has_value());
  EXPECT_FALSE(record(with("/parent", uuids::to_string(someOtherUUID()))).has_value());
  EXPECT_FALSE(record(with("/adopt", nlohmann::json::array())).has_value());
  const auto liveUUID = uuids::to_string(scene.object->getUUID());
  EXPECT_FALSE(record(with("/body/uuid", liveUUID)).has_value());
  EXPECT_FALSE(record(with("/body/children/0/uuid", liveUUID)).has_value());
  EXPECT_FALSE(record(with("/body/children/0/uuid", uuids::to_string(uuidOfNode(body)))).has_value());

  const auto cut = record(replication::buildRemoveSubtree(scene.object->getUUID()));
  ASSERT_TRUE(cut.has_value());
  EXPECT_EQ(cut->kind(), edits::CommandKind::cutObject);
  EXPECT_FALSE(record(replication::buildRemoveSubtree(someOtherUUID())).has_value());
}

TEST(EditHistorySubtree, ARefusedPasteTakesTheEditsOfItsChildrenWithIt)
{
  const auto scene = makeScene();
  const auto parent = addObject(scene, "Parent");
  const auto parentUUID = parent->getUUID();
  const auto body = clipboardBody("Pasted");
  edits::EditHistory history;
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRestoreObject(body, &parentUUID, 0)));
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRenameObject(childUUIDOf(body), "Renamed")));
  ASSERT_NO_FATAL_FAILURE(
    send(scene, history, replication::buildRenameObject(scene.object->getUUID(), "Unrelated")));
  for (int i = 0; i < 3; ++i)
  {
    ASSERT_NO_FATAL_FAILURE(undoStep(scene, history));
  }
  scene.objectManager->removeSubtree(parent);

  const auto outcome = history.redo(*scene.objectManager);
  EXPECT_EQ(outcome.result, HistoryResult::targetMissing);
  EXPECT_EQ(outcome.droppedDependents, 1u);
  ASSERT_EQ(history.redoDepth(), 1u);
  ASSERT_NO_FATAL_FAILURE(redoStep(scene, history));
  EXPECT_EQ(scene.object->getName(), "Unrelated");
}

TEST(EditHistorySubtree, ARefusedEditInsideAPastedObjectDropsThePaste)
{
  const auto scene = makeScene();
  const auto body = clipboardBody("Pasted");
  edits::EditHistory history;
  ASSERT_NO_FATAL_FAILURE(send(scene, history, replication::buildRestoreObject(body, nullptr, 0)));
  // Added by someone else, so only the live tree says it is inside the pasted object.
  const auto added = addChildObject(scene, "Added", scene.objectManager->getObjectByUUID(uuidOfNode(body)));
  const auto transform = transformOf(added);
  const auto before = transform->serialize();
  transform->setPosition({ 1, 0, 0 });
  history.record(edits::EditCommand::componentEdit(added->getUUID(), before, transform->serialize()));
  transform->setPosition({ 9, 9, 9 });

  const auto outcome = history.undo(*scene.objectManager);
  EXPECT_EQ(outcome.result, HistoryResult::targetChanged);
  EXPECT_EQ(outcome.droppedDependents, 1u);
  EXPECT_FALSE(history.canUndo());
}
