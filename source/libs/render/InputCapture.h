#ifndef INPUTCAPTURE_H
#define INPUTCAPTURE_H

#include <Replication.h>
#include <cstdint>
#include <vector>

namespace vke {
  class VulkanEngine;
}

// Captures the local keyboard + mouse so a client/editor can ship it to the authoritative server as an
// inputState message (the server is headless and has no window of its own). Lives in ECS3DRender
// because it reads the renderer's GLFW window.
namespace input {

// Mouse button bits, matching GLFW_MOUSE_BUTTON_{LEFT,RIGHT,MIDDLE} (0/1/2) via (1 << button).
enum MouseButtonBit : uint8_t {
  mouseButtonLeft   = 1u << 0,
  mouseButtonRight  = 1u << 1,
  mouseButtonMiddle = 1u << 2
};

struct InputSnapshot {
  std::vector<int> keys;   // currently-pressed key codes (GLFW), as the scripts' Key enum expects
  std::vector<KeyEvent> keyEvents;  // presses and releases since the last capture (KeyEventRecorder)
  // The main window or a detached panel window has focus; an unfocused capture carries no keys, mouse motion or
  // buttons.
  bool focused = true;

  // Mouse. Position is absolute (window pixels); delta is this frame's movement (cursor - previous
  // cursor); scroll is this frame's vertical wheel offset. buttons is a MouseButtonBit mask.
  float mouseX = 0.0f;
  float mouseY = 0.0f;
  float mouseDeltaX = 0.0f;
  float mouseDeltaY = 0.0f;
  float scrollY = 0.0f;
  uint8_t buttons = 0;

  // What the cursor points at, filled by setView; capture() leaves it empty because the scene view and its
  // camera belong to the app.
  replication::InputView view;
};

// keyEvents is what the app's KeyEventRecorder has taken since the last capture.
[[nodiscard]] InputSnapshot capture(const vke::VulkanEngine& renderer, std::vector<KeyEvent> keyEvents);

}



#endif //INPUTCAPTURE_H
