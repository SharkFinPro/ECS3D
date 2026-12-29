#ifndef CURSORGRAB_H
#define CURSORGRAB_H

#include "CursorLock.h"

#include <VulkanEngine/components/window/Window.h>
#include <memory>

namespace vke {
  class View;
  class VulkanEngine;
}

namespace input {

// Applies a CursorLock decision to the main window: hides and confines the cursor, turns on raw motion where the
// platform has it, and stops ImGui hovering widgets under the hidden cursor. Destroying it releases the cursor.
// It chains onto the window's focus callback, so at most one exists at a time.
class CursorGrab {
public:
  explicit CursorGrab(std::shared_ptr<vke::VulkanEngine> renderer);
  ~CursorGrab();

  CursorGrab(const CursorGrab&) = delete;
  CursorGrab& operator=(const CursorGrab&) = delete;

  // The inputs the window and ImGui know: focus, Escape, open popups and text fields, and a click in sceneView.
  // A focus loss is reported once.
  [[nodiscard]] CursorLockInputs readInputs(const vke::View& sceneView) const;

  void set(bool locked);

private:
  std::shared_ptr<vke::VulkanEngine> m_renderer;
  vke::EventListener<vke::WindowStateEvent> m_windowStateListener;
  bool m_locked = false;
};

}

#endif //CURSORGRAB_H
