#ifndef SAVEUI_H
#define SAVEUI_H

#include <VulkanEngine/components/window/Window.h>
#include "UnsavedChanges.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ProjectSerializer;
struct ProjectLocation;

namespace vke {
  class VulkanEngine;
}

// Editor file I/O: native file dialogs + drag-and-drop loading. save()/saveAs() are invoked by the
// KeybindDispatcher (Ctrl+S / Ctrl+Shift+S), wired in EditorApp rather than here. Save serializes the
// editor's replicated project straight to disk. A project lives in a folder (<folder>/project.ecs3d beside
// assets/ and scripts/): Save As picks a folder, Open takes a project file or, by drop, a folder. A legacy
// bare .json project keeps being saved in place until Save As moves it into a folder.
//
// Open/New apply the project locally (instant feedback) AND notify via a callback the EditorApp turns into a loadProject command (packing its now-current
// managers), so the authoritative server reloads + re-snapshots and everyone stays in sync.
//
// Also owns the "unsaved changes" gate: New, Open, a dropped project file, and closing the window all
// discard whatever is currently loaded, so they all route through guardDiscard() rather than acting
// immediately. requestNewProject()/requestOpen() are the guarded entry points EditorApp's menu calls;
// a dropped project and the close-request listener go through the same gate.
class SaveUI {
public:
  using LoadProjectCallback = std::function<void()>;
  // Called with the project folder (empty for none) when it changes. reopened is true for a project load, which
  // fires it before the load callback even if the folder is the same, and false for a Save As into a new folder.
  using ProjectRootCallback = std::function<void(const std::filesystem::path& root, bool reopened)>;
  // Writes the project's content that lives beside the project file into root (empty for a project with no
  // folder) before the project file is written. Returning false fails the save.
  using ContentWriter = std::function<bool(const std::filesystem::path& root)>;

  SaveUI(ProjectSerializer* projectSerializer, std::shared_ptr<vke::VulkanEngine> renderer);

  ~SaveUI();

  void setLoadProjectCallback(LoadProjectCallback callback);

  void setProjectRootCallback(ProjectRootCallback callback);

  void setContentWriter(ContentWriter writer);

  // While it returns false there is no project to save: Save and Save As refuse before opening a dialog or
  // writing anything.
  void setCanSaveProvider(std::function<bool()> provider);

  [[nodiscard]] bool canSave() const;

  // While it returns true, an import has yet to change the project, which counts as unsaved.
  void setPendingImportProvider(std::function<bool()> provider);

  // The project the editor was started on (--project), so Save writes it in place and Save As copies its
  // folder's content. No callback fires; the app has already pointed its asset cache at the root.
  void setStartupProject(const std::filesystem::path& argument);

  // The UTF-8 paths dropped on the window since the last call. A drop arrives during event polling, so the GUI
  // pass collects it. One that arrives inside a file dialog is not kept.
  [[nodiscard]] std::vector<std::string> takeDroppedPaths();

  // Opens a project folder or file, behind the unsaved-changes prompt.
  void requestLoad(const std::filesystem::path& path);

  // Save on a template (the built-in project, or a folder holding a template.json) acts as Save As, so
  // the template is not written. Returns false if no destination was chosen (a Save As dialog the user canceled) or the write failed,
  // so a caller discarding the current project afterward knows not to proceed.
  [[nodiscard]] bool save();

  // Picks a project folder and saves into it. False if the dialog was canceled or the save failed.
  bool saveAs();

  // For actions that write files into the project folder (imports, new scripts). On an untitled template, or
  // with no project folder, it logs why, starts Save As and returns true, and the caller must not write; the
  // user repeats the action once saved.
  [[nodiscard]] bool blockAssetWrites();

  void open();

  // path is a project folder, a ".ecs3d" file or a legacy project file.
  void loadFromFile(const std::filesystem::path& path);

  void createNewProject();

  // New/Open, guarded by the unsaved-changes prompt: if the project is dirty, the request is deferred
  // until the modal resolves; otherwise it runs immediately.
  void requestNewProject();

  void requestOpen();

  // Where the undo history stands (EditHistory::position), read whenever the project is saved or checked
  // for unsaved changes. Unset, the position is always 0.
  void setHistoryPositionProvider(std::function<std::uint64_t()> provider);

  // The send-path callbacks in EditorApp call this for an edit the undo history does not hold, so the gate
  // knows the loaded project no longer matches what's on disk until the next save. An edit the history
  // does hold needs no call: undoing it back to the save point makes the project clean again. This only
  // counts edits *this* editor sent - an edit from another editor connected to the same server arrives as
  // an incoming message, not through these callbacks, so it isn't reflected here.
  void markEdited();

  // A value edit is being sent every frame but is not in the history until it commits.
  void beginUncommittedEdit();
  void endUncommittedEdit();

  [[nodiscard]] bool isDirty() const;

  // The server holds a project other than the one the save file and folder describe, for the reason given.
  // Save then asks for a folder, and closing or opening prompts, since the held project has no file.
  void forgetSaveTarget(const std::string& reason);

  // Draws the "unsaved changes" modal when a guarded action is pending. Called every frame, regardless
  // of whether the rest of the GUI is shown, so a window-close prompt can't be hidden behind a toggled-off
  // UI.
  void displayUnsavedChangesModal();

  // The label for a project that is not saved to a folder yet (an untitled template or a new project); nothing
  // once it is.
  [[nodiscard]] std::optional<std::string> documentTitle() const;

private:
  // What to do once the unsaved-changes prompt (if any) has been resolved.
  enum class PendingDiscard {
    none,
    newProject,
    open,
    loadFile,
    closeWindow
  };

  // Apply a project blob locally (instant feedback) + forward it to the authoritative server.
  // projectFile and root are empty for a project with no folder yet. Nothing changes if the blob is refused.
  bool loadProjectBlob(const std::string& projectJson, const std::filesystem::path& projectFile,
                       const std::filesystem::path& root);

  // Runs the action directly if the project isn't dirty; otherwise defers it behind the modal.
  void guardDiscard(PendingDiscard action, std::filesystem::path path = {});

  void performDiscard(PendingDiscard action, const std::filesystem::path& path);

  ProjectSerializer* m_projectSerializer;

  std::shared_ptr<vke::VulkanEngine> m_renderer;

  LoadProjectCallback m_onLoadProject;

  ProjectRootCallback m_onProjectRoot;

  ContentWriter m_contentWriter;

  std::function<bool()> m_canSave;

  std::function<bool()> m_importPending;

  std::filesystem::path m_saveFile;

  std::filesystem::path m_projectRoot;

  bool m_isTemplate = false;
  std::optional<std::string> m_templateName;
  bool m_savedToFolderSinceOpen = false;

  std::vector<std::string> m_droppedPaths;

  vke::EventListener<vke::DropEvent> m_dropEventListener;
  vke::EventListener<vke::CloseRequestEvent> m_closeRequestListener;

  UnsavedChanges m_unsavedChanges;
  DiscardActivity m_discardActivity;
  std::function<std::uint64_t()> m_historyPosition;
  [[nodiscard]] std::uint64_t historyPosition() const;

  PendingDiscard m_pendingDiscard = PendingDiscard::none;
  std::filesystem::path m_pendingLoadPath;
  bool m_showUnsavedChangesModal = false;

  [[nodiscard]] static bool chooseProjectFile(std::filesystem::path& file);

  // With a non-empty defaultName the dialog is a save dialog prefilled with it, since a folder picker cannot be.
  [[nodiscard]] static bool chooseSaveFolder(std::filesystem::path& folder, const std::filesystem::path& startIn,
                                             const std::string& defaultName);

  // True, after logging why, when canSave() is false.
  [[nodiscard]] bool refuseSave() const;

  [[nodiscard]] bool writeProject(const std::filesystem::path& root, const std::filesystem::path& file);

  [[nodiscard]] bool saveToFolder(const std::filesystem::path& folder);

  // Sets m_isTemplate and m_templateName from where the project came from; a New project is neither.
  void setOrigin(const ProjectLocation& location);

  void updateWindowTitle();

  // Adds a saved or opened project to the shared recent list; never an untitled template.
  void recordRecent(const ProjectLocation& location, bool savedToFolderSinceOpen) const;

  void setProjectRoot(const std::filesystem::path& root, bool reopened);

  void registerWindowEvents();
};



#endif //SAVEUI_H
