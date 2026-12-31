#include "EditorApp.h"
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <objects/ObjectManager.h>
#include <ObjectGUIManager.h>
#include <Keybinds.h>
#include <imgui.h>
#include <optional>
#include <string>

namespace {
  // The keybind table only carries a chord, not display text - MenuItem's shortcut column wants the same
  // "Ctrl+Shift+Z" spelling Settings shows for a rebind, or nothing when the action is unbound.
  std::string shortcutFor(const KeybindTable& table, const EditorAction action)
  {
    const auto chord = table.binding(action);
    return chord ? formatChord(*chord) : std::string();
  }
}

bool EditorApp::requestUndo()
{
  if (undoRedoRequestBlocked())
  {
    return true;
  }

  const auto redoDepthBefore = m_playHistory.current().redoDepth();
  m_terrainUndo.startRequest();
  undo();

  if (gainedOneEntry(redoDepthBefore, m_playHistory.current().redoDepth()))
  {
    beginUndoRedoPending();
    return true;
  }

  return false;
}

bool EditorApp::requestRedo()
{
  if (undoRedoRequestBlocked())
  {
    return true;
  }

  const auto undoDepthBefore = m_playHistory.current().undoDepth();
  m_terrainUndo.startRequest();
  redo();

  if (gainedOneEntry(undoDepthBefore, m_playHistory.current().undoDepth()))
  {
    beginUndoRedoPending();
    return true;
  }

  return false;
}

bool EditorApp::undoRedoRequestBlocked()
{
  return m_undoRedoGate.blocked();
}

void EditorApp::beginUndoRedoPending()
{
  m_undoRedoGate.begin(m_historyReplies);
  m_terrainUndo.begin();
}

void EditorApp::clearUndoRedoPending()
{
  m_undoRedoGate.clear();
  m_terrainUndo.reset();
}

void EditorApp::clearEditHistory()
{
  m_playHistory.clear();
  clearUndoRedoPending();
}

void EditorApp::displayUndoRedoMenuItem(const bool isUndo, const std::optional<std::string>& label,
                                        const bool enabled)
{
  const char* verb = isUndo ? "Undo" : "Redo";
  const std::string text = std::string(verb) + (label ? " " + *label : std::string());

  const std::string shortcut = shortcutFor(*m_keybindTable, isUndo ? EditorAction::undo : EditorAction::redo);
  // nullptr rather than "" for an unbound action - an empty shortcut column still reserves the same
  // layout space "Ctrl+Z" would, which reads as a blank rather than nothing.
  const char* shortcutText = shortcut.empty() ? nullptr : shortcut.c_str();

  ImGui::BeginDisabled(!enabled);
  if (ImGui::MenuItem(text.c_str(), shortcutText))
  {
    if (isUndo)
    {
      static_cast<void>(requestUndo());
    }
    else
    {
      static_cast<void>(requestRedo());
    }
  }
  ImGui::EndDisabled();
}

const ObjectManager* EditorApp::currentObjects() const
{
  const auto scene = m_sceneManager->getCurrentScene();
  return scene ? scene->getObjectManager().get() : nullptr;
}

void EditorApp::displayClipboardMenuItems(const ObjectManager* objectManager)
{
  const auto item = [this](const char* label, const EditorAction action, const bool enabled) {
    const std::string shortcut = shortcutFor(*m_keybindTable, action);
    return ImGui::MenuItem(label, shortcut.empty() ? nullptr : shortcut.c_str(), false, enabled);
  };

  const bool loaded = objectManager != nullptr;
  if (item("Cut", EditorAction::cutSelection, loaded && m_objectGUIManager->canCutSelection()))
  {
    m_objectGUIManager->cutSelection(objectManager);
  }
  if (item("Copy", EditorAction::copySelection, loaded && m_objectGUIManager->canCopySelection()))
  {
    m_objectGUIManager->copySelection(objectManager);
  }
  if (item("Paste", EditorAction::pasteClipboard, m_objectGUIManager->canPaste(objectManager)))
  {
    m_objectGUIManager->pasteClipboard(objectManager);
  }
}

void EditorApp::displayEditMenuItems()
{
  const auto* objectManager = currentObjects();

  const auto undoLabel = objectManager
    ? m_playHistory.current().nextUndoLabel(*objectManager, m_assetRegistry.get())
    : std::nullopt;
  const auto redoLabel = objectManager
    ? m_playHistory.current().nextRedoLabel(*objectManager, m_assetRegistry.get())
    : std::nullopt;

  // Not blocking on undoRedoRequestBlocked() here would leave a stale-looking enabled item during the
  // gate's window; calling it also lets the gate clear itself once its timeout has passed, even if
  // neither handler below got a chance to.
  const bool requestInFlight = undoRedoRequestBlocked();

  displayUndoRedoMenuItem(true, undoLabel, canActOnHistoryItem(undoLabel, m_serverEditable, requestInFlight));
  displayUndoRedoMenuItem(false, redoLabel, canActOnHistoryItem(redoLabel, m_serverEditable, requestInFlight));

  ImGui::Separator();
  displayClipboardMenuItems(objectManager);
}
