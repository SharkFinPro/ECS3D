#include "EditHistoryFixtures.h"
#include "edits/HistoryWire.h"
#include "edits/PlaySessionHistory.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace editHistoryFixtures;

  void renameStep(edits::EditHistory& history, const std::shared_ptr<Object>& object, const std::string& name)
  {
    const auto before = object->getName();
    object->setName(name);
    history.record(edits::EditCommand::renameObject(object->getUUID(), before, name));
  }

  void nudgeStep(edits::EditHistory& history, const std::shared_ptr<Object>& object, const float x)
  {
    const auto transform = transformOf(object);
    const auto before = transform->serialize();
    transform->setPosition({ x, 0, 0 });
    history.record(edits::EditCommand::componentEdit(object->getUUID(), before, transform->serialize()));
  }

  void applyTo(ObjectManager& objects, const edits::HistoryOutcome& outcome)
  {
    ASSERT_TRUE(outcome.ok());

    if (outcome.messagePayload)
    {
      ASSERT_EQ(replication::applyComponentEdit(objects, *outcome.messagePayload),
                replication::ComponentEditResult::applied);
    }
    else
    {
      ASSERT_TRUE(outcome.jsonPayload.has_value());
      ASSERT_EQ(replication::applySceneEdit(objects, *outcome.jsonPayload), replication::SceneEditResult::applied);
    }
  }

  // Undoes the top step, applies it to the view and returns its entry id.
  std::uint64_t undoStep(const Scene& scene, edits::EditHistory& history)
  {
    const auto outcome = history.undo(*scene.objectManager);
    applyTo(*scene.objectManager, outcome);
    return outcome.entryId;
  }

  std::uint64_t redoStep(const Scene& scene, edits::EditHistory& history)
  {
    const auto outcome = history.redo(*scene.objectManager);
    applyTo(*scene.objectManager, outcome);
    return outcome.entryId;
  }

  // [rename, move to 1, move to 2], the rename being independent of the moves.
  void recordRenameAndTwoMoves(const Scene& scene, edits::EditHistory& history)
  {
    renameStep(history, scene.object, "Renamed");
    nudgeStep(history, scene.object, 1.0f);
    nudgeStep(history, scene.object, 2.0f);
  }
}

TEST(HistoryRejection, ARefusedUndoRemovesTheStepAndItsOlderDependents)
{
  auto scene = makeScene();
  edits::EditHistory history;
  recordRenameAndTwoMoves(scene, history);
  const auto saved = history.position();
  const auto id = undoStep(scene, history);

  const auto rejection = history.reportRejected(id, *scene.objectManager);

  ASSERT_TRUE(rejection.has_value());
  EXPECT_TRUE(rejection->wasUndo);
  EXPECT_EQ(rejection->label, "Edit Transform");
  EXPECT_EQ(rejection->droppedDependents, 1u);
  EXPECT_EQ(history.undoDepth(), 1u);
  EXPECT_EQ(history.redoDepth(), 0u);
  EXPECT_EQ(history.nextUndoLabel(*scene.objectManager), std::optional<std::string>("Rename Renamed"));
  EXPECT_NE(history.position(), saved);

  const auto position = history.position();
  EXPECT_FALSE(history.reportRejected(id, *scene.objectManager).has_value());
  EXPECT_EQ(history.position(), position);
  EXPECT_EQ(history.undoDepth(), 1u);
}

TEST(HistoryRejection, ARefusedRedoRemovesTheStepAndItsRedoDependents)
{
  auto scene = makeScene();
  edits::EditHistory history;
  renameStep(history, scene.object, "Renamed");
  const auto renamed = history.position();
  nudgeStep(history, scene.object, 1.0f);
  nudgeStep(history, scene.object, 2.0f);
  undoStep(scene, history);
  const auto undone = undoStep(scene, history);
  const auto redone = redoStep(scene, history);
  EXPECT_NE(redone, undone); // each request has its own id

  const auto rejection = history.reportRejected(redone, *scene.objectManager);

  ASSERT_TRUE(rejection.has_value());
  EXPECT_FALSE(rejection->wasUndo);
  EXPECT_EQ(rejection->droppedDependents, 1u);
  EXPECT_EQ(history.undoDepth(), 1u);
  EXPECT_EQ(history.redoDepth(), 0u);
  EXPECT_EQ(history.position(), renamed);
}

TEST(HistoryRejection, ALateRefusalLeavesNoLaterUndoneStateReadingAsSaved)
{
  auto scene = makeScene();
  const auto other = addObject(scene, "Other");
  edits::EditHistory history;
  renameStep(history, scene.object, "A");
  const auto saved = history.position();
  renameStep(history, other, "B");
  const auto refused = undoStep(scene, history);
  undoStep(scene, history);

  ASSERT_TRUE(history.reportRejected(refused, *scene.objectManager).has_value());
  redoStep(scene, history);

  EXPECT_NE(history.position(), saved);
}

TEST(HistoryRejection, AnUndoRefusalArrivingAfterTheRedoDropsNothing)
{
  auto scene = makeScene();
  edits::EditHistory history;
  recordRenameAndTwoMoves(scene, history);
  const auto saved = history.position();
  const auto undone = undoStep(scene, history);
  redoStep(scene, history);

  EXPECT_FALSE(history.reportRejected(undone, *scene.objectManager).has_value());
  EXPECT_EQ(history.undoDepth(), 3u);
  EXPECT_EQ(history.redoDepth(), 0u);
  EXPECT_EQ(history.position(), saved);
}

TEST(HistoryRejection, AStepClearedByANewEditIsUnknown)
{
  auto scene = makeScene();
  edits::EditHistory history;
  recordRenameAndTwoMoves(scene, history);
  const auto id = undoStep(scene, history);
  nudgeStep(history, scene.object, 3.0f);

  EXPECT_FALSE(history.reportRejected(id, *scene.objectManager).has_value());
  EXPECT_EQ(history.undoDepth(), 3u);
}

TEST(HistoryRejection, AStepSentBeforePlayIsFoundInTheStash)
{
  auto scene = makeScene();
  edits::PlaySessionHistory history;
  history.observeStatus(SceneStatus::stopped);
  recordRenameAndTwoMoves(scene, history.current());
  const auto id = undoStep(scene, history.current());
  ASSERT_TRUE(history.requestStart());

  const auto rejection = history.reportRejected(id, *scene.objectManager);

  ASSERT_TRUE(rejection.has_value());
  EXPECT_TRUE(rejection->wasUndo);
  EXPECT_FALSE(history.reportRejected(id, *scene.objectManager).has_value());
  ASSERT_TRUE(history.requestStop());
  EXPECT_EQ(history.current().undoDepth(), 1u);
  EXPECT_EQ(history.current().redoDepth(), 0u);
}

// The server's copy no longer holds the object the editor's view still has, so it refuses the undo.
TEST(HistoryRejection, AServerRefusalRoundTripsAndOlderStepsStillUndo)
{
  auto scene = makeScene();
  const auto doomed = addObject(scene, "Doomed");
  edits::EditHistory history;
  nudgeStep(history, scene.object, 1.0f);
  nudgeStep(history, doomed, 1.0f);

  const auto server = makeScratchCopy(*scene.objectManager);
  server->removeObject(server->getObjectByUUID(doomed->getUUID()));
  server->deleteObjectsMarkedForDeletion();

  const auto outcome = history.undo(*scene.objectManager);
  ASSERT_TRUE(outcome.messagePayload.has_value());
  const auto step = edits::unpackHistoryStep(edits::packHistoryStep(outcome.entryId, *outcome.messagePayload));
  ASSERT_TRUE(step.has_value());
  const auto result = replication::applyComponentEdit(*server, step->inner);
  ASSERT_NE(result, replication::ComponentEditResult::applied);

  const auto refusal = edits::unpackHistoryRefusal(
    edits::packHistoryRefusal(step->entryId, std::string(replication::describe(result))));
  ASSERT_TRUE(refusal.has_value());
  ASSERT_TRUE(history.reportRejected(refusal->entryId, *scene.objectManager).has_value());

  ASSERT_EQ(history.undoDepth(), 1u);
  applyTo(*server, history.undo(*scene.objectManager));
}

// A grouped Inspector change sends one message per component, and the server may refuse any number of them.
TEST(HistoryRejection, ARefusedComponentGroupIsRemovedOnceUnderItsOneId)
{
  auto scene = makeScene();
  const auto other = addObject(scene, "Other");
  edits::EditHistory history;
  nudgeStep(history, scene.object, 1.0f);

  std::vector<edits::EditCommand> group;
  for (const auto& object : { scene.object, other })
  {
    const auto transform = transformOf(object);
    const auto before = transform->serialize();
    transform->setPosition({ 5, 0, 0 });
    group.push_back(edits::EditCommand::componentEdit(object->getUUID(), before, transform->serialize()));
  }
  history.recordBatch(std::move(group));

  const auto outcome = history.undo(*scene.objectManager);
  ASSERT_EQ(outcome.messagePayloads.size(), 2u);
  EXPECT_NE(outcome.entryId, 0u);

  const auto rejection = history.reportRejected(outcome.entryId, *scene.objectManager);

  ASSERT_TRUE(rejection.has_value());
  EXPECT_EQ(rejection->label, "Edit Transform on 2 Objects");
  EXPECT_EQ(rejection->droppedDependents, 1u);
  EXPECT_EQ(history.undoDepth(), 0u);
  EXPECT_EQ(history.redoDepth(), 0u);
  EXPECT_FALSE(history.reportRejected(outcome.entryId, *scene.objectManager).has_value());
}
