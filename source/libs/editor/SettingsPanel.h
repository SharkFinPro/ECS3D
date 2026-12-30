#ifndef SETTINGSPANEL_H
#define SETTINGSPANEL_H

#include "KeybindCaptureFrame.h"
#include "KeybindRebindFlow.h"
#include <Keybinds.h>
#include <memory>
#include <optional>

class SettingsStore;
class KeybindTable;
class KeybindDispatcher;

namespace vke {
  class VulkanEngine;
}

// The editor's user-preferences panel: a left nav of sections beside the selected section's content.
// A dockable window like every other editor surface, never a modal, and there is no Apply step - an
// edit takes effect on the next frame and the store's debounced write persists it.
//
// User preferences only. Project configuration is replicated state and goes through the editor's normal
// edit path instead.
class SettingsPanel {
public:
  // The store outlives the panel: both are owned by the editor app. renderer/keybindTable/
  // keybindDispatcher are shared with EditorApp the way every other subsystem is; renderer is where a
  // Viewport edit applies live, through its vke::Camera. sessionDebugScripts is the script mode of the server this
  // editor spawned, empty for a server it only attached to.
  SettingsPanel(SettingsStore& settings, std::shared_ptr<vke::VulkanEngine> renderer,
               std::shared_ptr<KeybindTable> keybindTable,
               std::shared_ptr<KeybindDispatcher> keybindDispatcher,
               std::optional<bool> sessionDebugScripts);

  // Copies the stored Appearance overrides onto the theme tokens. Call before the first applyStyle(),
  // so the editor comes up in the theme it was left in rather than repainting on the first frame.
  static void applyStoredTheme(const SettingsStore& settings);

  void displayGui();

  // Shows the panel and asks ImGui to focus it, so the menu entry works whether or not it was already
  // open behind another window in the same dock node.
  void open();

  [[nodiscard]] bool isOpen() const;

  // Persists the new state alongside it, so the editor comes back up as it was left.
  void setOpen(bool open);

  // Ends an in-progress key capture, for a frame that will not draw the Keybinds list at all.
  void abandonKeyCapture();

private:
  enum class Section {
    appearance,
    viewport,
    display,
    sound,
    keybinds,
    scripts
  };

  SettingsStore* m_settings;

  std::shared_ptr<vke::VulkanEngine> m_renderer;

  std::shared_ptr<KeybindTable> m_keybindTable;
  std::shared_ptr<KeybindDispatcher> m_keybindDispatcher;
  KeybindRebindFlow m_rebindFlow;

  std::optional<bool> m_sessionDebugScripts;

  // Asked of the device once, as the question copies its whole description.
  bool m_canCompressTextures;

  Section m_section = Section::appearance;

  bool m_open;
  bool m_focusRequested = false;

  // What the frame rate field shows while it is being edited; the store only sees it on commit.
  int m_maxFpsDraft = 0;
  bool m_maxFpsEditing = false;
  bool m_framePacingDrawn = false;
  KeybindCaptureFrame m_captureFrame;

  // The last limited cap, restored when "Unlimited frame rate" is unchecked.
  int m_lastLimitedFps = 0;

  void displayNav();

  void displayAppearance();

  void displayViewport();

  void displayFramePacing();

  void displayMotion() const;

  void displayRendering();

  // Defined in SettingsPanelGraphics.cpp.
  void displayGraphicsQuality();

  void displayPostProcessing();

  void displaySound();

  void displayKeybinds();

  void displayScripts();

  void displayKeybindConflictModal();

  // Arms the dispatcher key capture; the chord it produces goes to m_rebindFlow.
  void armCaptureFor(EditorAction action);

  // Cancels the dispatcher's capture when the flow no longer has one, and the flow's when the dispatcher
  // lost its own (Escape).
  void syncCapture(bool visible);

  void drawWindow();
};

#endif  // SETTINGSPANEL_H
