#include <gtest/gtest.h>

#include "EditHistoryFixtures.h"
#include "edits/PlaySessionHistory.h"
#include <UnsavedChanges.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <type_traits>

namespace {
  using namespace editHistoryFixtures;

  // The should-close flag as vke::Window keeps it, for both the title bar's requestClose() and a native
  // close: it is set first, then the listener runs.
  struct FakeWindow {
    bool shouldClose = false;
    bool minimized = false;
    std::function<void()> onCloseRequest;

    [[nodiscard]] bool isMinimized() const
    {
      return minimized;
    }

    void minimize()
    {
      minimized = true;
    }

    void restore()
    {
      minimized = false;
    }

    void requestClose()
    {
      shouldClose = true;
      onCloseRequest();
    }

    void cancelClose()
    {
      shouldClose = false;
    }

    void close()
    {
      shouldClose = true;
    }

    [[nodiscard]] bool isOpen() const
    {
      return !shouldClose;
    }
  };

  struct ClosingEditor {
    FakeWindow window;
    bool dirty = false;
    bool promptShowing = false;
    DiscardActivity activity;
    DiscardDecision decision = DiscardDecision::performNow;

    explicit ClosingEditor(const bool unsavedEdits = false)
      : dirty(unsavedEdits)
    {
      window.onCloseRequest = [this] {
        decision = answerCloseRequest(window, dirty, promptShowing, activity.isBusy());
        promptShowing = promptShowing || decision == DiscardDecision::prompt;
      };
    }
  };

  // A scene, its history and the unsaved-changes tracker, wired the way the editor wires them: the
  // tracker reads the history's position, and a recorded edit does not call markEdited.
  struct Project {
    Scene scene = makeScene();
    edits::EditHistory history;
    UnsavedChanges changes;
    float x = 0.0f;

    [[nodiscard]] bool dirty() const
    {
      return changes.isDirty(history.position());
    }

    void save()
    {
      changes.markSaved(history.position());
    }

    void edit()
    {
      const auto transform = transformOf(scene.object);
      const auto before = transform->serialize();
      x += 1.0f;
      transform->setPosition({ x, 0, 0 });
      history.record(edits::EditCommand::componentEdit(scene.object->getUUID(), before, transform->serialize()));
    }

    bool undo()
    {
      const auto outcome = history.undo(*scene.objectManager);
      if (!outcome.ok())
      {
        return false;
      }

      replication::applyComponentEdit(*scene.objectManager, *outcome.messagePayload);
      return true;
    }

    bool redo()
    {
      const auto outcome = history.redo(*scene.objectManager);
      if (!outcome.ok())
      {
        return false;
      }

      replication::applyComponentEdit(*scene.objectManager, *outcome.messagePayload);
      return true;
    }
  };
}

TEST(UnsavedChanges, StartsClean)
{
  const UnsavedChanges changes;

  EXPECT_FALSE(changes.isDirty(0));
}

TEST(UnsavedChanges, AnEditMakesItDirtyAndASaveMakesItCleanAgain)
{
  UnsavedChanges changes;

  changes.markEdited();
  EXPECT_TRUE(changes.isDirty(0));

  changes.markSaved(0);
  EXPECT_FALSE(changes.isDirty(0));
}

TEST(UnsavedChanges, APendingImportIsDirtyOnlyWhileItIsPending)
{
  UnsavedChanges changes;
  changes.markSaved(0);
  EXPECT_TRUE(changes.isDirty(0, true));

  changes.beginUncommittedEdit();
  changes.endUncommittedEdit();
  changes.markSaved(0);
  EXPECT_TRUE(changes.isDirty(0, true));
  EXPECT_FALSE(changes.isDirty(0, false));
}

TEST(UnsavedChanges, AnEditAfterASaveIsDirtyAgain)
{
  UnsavedChanges changes;
  changes.markEdited();
  changes.markSaved(0);
  ASSERT_FALSE(changes.isDirty(0));

  changes.markEdited();

  EXPECT_TRUE(changes.isDirty(0));
}

TEST(UnsavedChanges, SeveralEditsNeedOnlyOneSave)
{
  UnsavedChanges changes;
  changes.markEdited();
  changes.markEdited();
  changes.markEdited();
  ASSERT_TRUE(changes.isDirty(0));

  changes.markSaved(0);

  EXPECT_FALSE(changes.isDirty(0));
}

TEST(UnsavedChanges, SavingACleanProjectLeavesItClean)
{
  UnsavedChanges changes;

  changes.markSaved(0);

  EXPECT_FALSE(changes.isDirty(0));
}

TEST(DecideDiscard, CoversEveryCombination)
{
  EXPECT_EQ(decideDiscard(false, false), DiscardDecision::performNow);
  EXPECT_EQ(decideDiscard(false, true), DiscardDecision::performNow);
  EXPECT_EQ(decideDiscard(true, false), DiscardDecision::prompt);
  EXPECT_EQ(decideDiscard(true, true), DiscardDecision::ignore);
}

TEST(UnsavedChanges, UndoingBackToTheSavePointIsClean)
{
  Project project;
  project.save();

  project.edit();
  ASSERT_TRUE(project.dirty());

  ASSERT_TRUE(project.undo());

  EXPECT_FALSE(project.dirty());
}

TEST(UnsavedChanges, RedoingAfterUndoingToTheSavePointIsDirtyAgain)
{
  Project project;
  project.save();
  project.edit();
  ASSERT_TRUE(project.undo());
  ASSERT_FALSE(project.dirty());

  ASSERT_TRUE(project.redo());

  EXPECT_TRUE(project.dirty());
}

TEST(UnsavedChanges, UndoingPastASavedEditIsDirtyAndRedoingBackIsClean)
{
  Project project;
  project.edit();
  project.save();
  ASSERT_FALSE(project.dirty());

  ASSERT_TRUE(project.undo());
  EXPECT_TRUE(project.dirty());

  ASSERT_TRUE(project.redo());
  EXPECT_FALSE(project.dirty());
}

TEST(UnsavedChanges, ANewEditAfterUndoDoesNotMatchTheSavedDepth)
{
  Project project;
  project.edit();
  project.save();
  const auto savedDepth = project.history.undoDepth();

  ASSERT_TRUE(project.undo());
  project.edit();

  ASSERT_EQ(project.history.undoDepth(), savedDepth);
  EXPECT_TRUE(project.dirty());
}

TEST(UnsavedChanges, TrimmingPastTheSavePointKeepsItDirtyAllTheWayBack)
{
  Project project;
  project.save();

  for (std::size_t i = 0; i <= edits::EditHistory::maxDepth; ++i)
  {
    project.edit();
  }
  ASSERT_EQ(project.history.undoDepth(), edits::EditHistory::maxDepth);

  while (project.history.canUndo())
  {
    ASSERT_TRUE(project.undo());
  }

  EXPECT_TRUE(project.dirty());
}

TEST(UnsavedChanges, TrimmingKeepsASavePointThatIsStillOnTheStack)
{
  Project project;
  project.edit();
  project.edit();
  project.save();

  for (std::size_t i = 0; i < edits::EditHistory::maxDepth - 2; ++i)
  {
    project.edit();
  }
  ASSERT_EQ(project.history.undoDepth(), edits::EditHistory::maxDepth);
  project.edit();
  ASSERT_EQ(project.history.undoDepth(), edits::EditHistory::maxDepth);

  for (std::size_t i = 0; i < edits::EditHistory::maxDepth - 1; ++i)
  {
    ASSERT_TRUE(project.undo());
  }

  EXPECT_FALSE(project.dirty());
}

TEST(UnsavedChanges, ClearingAHistoryHoldingTheSavePointKeepsItDirty)
{
  Project project;
  project.edit();
  project.save();

  project.history.clear();

  EXPECT_TRUE(project.dirty());
}

TEST(UnsavedChanges, ClearingAnEmptyHistoryStaysClean)
{
  Project project;
  project.save();

  project.history.clear();

  EXPECT_FALSE(project.dirty());
}

TEST(UnsavedChanges, ARefusedUndoNeverReadsClean)
{
  Project project;
  project.save();
  project.edit();

  transformOf(project.scene.object)->setPosition({ 99, 0, 0 });
  const auto outcome = project.history.undo(*project.scene.objectManager);
  ASSERT_FALSE(outcome.ok());
  ASSERT_FALSE(project.history.canUndo());

  EXPECT_TRUE(project.dirty());
}

TEST(UnsavedChanges, AnEditOutsideTheHistoryOutlivesUndoingAnotherEdit)
{
  Project project;
  project.save();

  project.edit();
  project.changes.markEdited();
  ASSERT_TRUE(project.undo());

  EXPECT_TRUE(project.dirty());

  project.save();
  EXPECT_FALSE(project.dirty());
}

TEST(UnsavedChanges, AnUncommittedEditKeepsItDirtyUntilItCommits)
{
  Project project;
  project.save();

  project.changes.beginUncommittedEdit();
  EXPECT_TRUE(project.dirty());

  project.changes.endUncommittedEdit();
  EXPECT_FALSE(project.dirty());
}

TEST(UnsavedChanges, ASaveAfterLoadingStartsFromTheNewHistory)
{
  Project project;
  project.edit();
  project.changes.markEdited();

  project.history.clear();
  project.save();

  EXPECT_FALSE(project.dirty());

  project.edit();
  EXPECT_TRUE(project.dirty());
  ASSERT_TRUE(project.undo());
  EXPECT_FALSE(project.dirty());
}

TEST(UnsavedChanges, APlaySessionHistoryNeverMovesTheAuthoredPosition)
{
  Project project;
  edits::PlaySessionHistory sessions;
  sessions.observeStatus(SceneStatus::stopped);
  const auto saved = sessions.authoredPosition();

  ASSERT_TRUE(sessions.requestStart());
  const auto transform = transformOf(project.scene.object);
  const auto before = transform->serialize();
  transform->setPosition({ 5, 0, 0 });
  sessions.current().record(
    edits::EditCommand::componentEdit(project.scene.object->getUUID(), before, transform->serialize()));

  EXPECT_EQ(sessions.authoredPosition(), saved);
  EXPECT_NE(sessions.current().position(), saved);

  ASSERT_TRUE(sessions.requestStop());
  EXPECT_EQ(sessions.authoredPosition(), saved);
  EXPECT_EQ(sessions.current().position(), saved);
}

TEST(UnsavedChanges, ARecordedEditNeedsALatchOnlyWhilePlayingOrDisconnected)
{
  EXPECT_FALSE(editNeedsLatch(false, true));
  EXPECT_TRUE(editNeedsLatch(true, true));
  EXPECT_TRUE(editNeedsLatch(false, false));
}

TEST(UnsavedChanges, AProjectLoadedDuringPlayStaysCleanWhenTheStopArrives)
{
  edits::PlaySessionHistory sessions;
  sessions.observeStatus(SceneStatus::stopped);
  ASSERT_TRUE(sessions.requestStart());
  sessions.observeStatus(SceneStatus::running);

  // Open/New: the history is cleared, then the new project's save point is taken.
  sessions.clear();
  UnsavedChanges changes;
  changes.markSaved(sessions.authoredPosition());
  ASSERT_FALSE(changes.isDirty(sessions.authoredPosition()));

  // The server reports the loaded project stopped.
  sessions.observeStatus(SceneStatus::stopped);

  EXPECT_FALSE(changes.isDirty(sessions.authoredPosition()));
}

TEST(UnsavedChanges, AnEditHistoryCannotBeCopied)
{
  static_assert(!std::is_copy_constructible_v<edits::EditHistory>);
  static_assert(!std::is_copy_assignable_v<edits::EditHistory>);
  static_assert(std::is_move_constructible_v<edits::EditHistory>);
  SUCCEED();
}

TEST(UnsavedChanges, ACloseRequestOnACleanProjectCloses)
{
  ClosingEditor editor;

  editor.window.requestClose();

  EXPECT_EQ(editor.decision, DiscardDecision::performNow);
  EXPECT_FALSE(editor.window.isOpen());
  EXPECT_FALSE(editor.promptShowing);
}

TEST(UnsavedChanges, ACloseRequestOnADirtyProjectIsHeldForThePrompt)
{
  ClosingEditor editor(true);

  editor.window.requestClose();

  EXPECT_EQ(editor.decision, DiscardDecision::prompt);
  EXPECT_TRUE(editor.window.isOpen());
  EXPECT_TRUE(editor.promptShowing);
}

TEST(UnsavedChanges, ARepeatedCloseRequestKeepsTheWindowOpenUntilThePromptIsConfirmed)
{
  ClosingEditor editor(true);
  editor.window.requestClose();
  ASSERT_TRUE(editor.promptShowing);

  editor.window.requestClose();

  EXPECT_EQ(editor.decision, DiscardDecision::ignore);
  EXPECT_TRUE(editor.window.isOpen());
  EXPECT_TRUE(editor.promptShowing);

  editor.window.close();

  EXPECT_FALSE(editor.window.isOpen());
}

TEST(UnsavedChanges, ACloseRequestInsideAFileDialogIsVetoedAndStartsNothing)
{
  for (const bool dirty : { false, true })
  {
    ClosingEditor editor(dirty);
    editor.window.minimize();

    {
      // A Save As dialog opened from the Save button: two scopes deep.
      const auto resolving = editor.activity.begin();
      {
        const auto dialog = editor.activity.begin();
      }

      editor.window.requestClose();
    }

    EXPECT_EQ(editor.decision, DiscardDecision::ignore);
    EXPECT_TRUE(editor.window.isOpen());
    EXPECT_FALSE(editor.promptShowing);
    EXPECT_TRUE(editor.window.minimized);
    EXPECT_FALSE(editor.activity.isBusy());
  }
}

TEST(UnsavedChanges, ADiscardRequestInsideAFileDialogIsIgnored)
{
  EXPECT_EQ(decideDiscard(false, false, true), DiscardDecision::ignore);
  EXPECT_EQ(decideDiscard(true, false, true), DiscardDecision::ignore);
  EXPECT_EQ(decideDiscard(true, false, false), DiscardDecision::prompt);
}

TEST(UnsavedChanges, ACloseRequestThatNeedsThePromptRestoresAMinimizedWindow)
{
  ClosingEditor editor(true);
  editor.window.minimize();

  editor.window.requestClose();

  EXPECT_FALSE(editor.window.minimized);

  // Minimized again with the prompt still waiting.
  editor.window.minimize();
  editor.window.requestClose();

  EXPECT_FALSE(editor.window.minimized);
  EXPECT_TRUE(editor.window.isOpen());
}

TEST(UnsavedChanges, ACloseRequestOnACleanProjectLeavesAMinimizedWindowAlone)
{
  ClosingEditor editor;
  editor.window.minimize();

  editor.window.requestClose();

  EXPECT_TRUE(editor.window.minimized);
  EXPECT_FALSE(editor.window.isOpen());
}
