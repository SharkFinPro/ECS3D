#ifndef CURSORLOCK_H
#define CURSORLOCK_H

#include "InputCapture.h"

namespace input {

struct CursorLockInputs {
  // A script asked for the lock.
  bool wanted = false;
  bool windowFocused = false;
  // The window lost focus or was minimized since the last update, even if it has both back already.
  bool focusLost = false;
  bool escapePressed = false;
  // A menu, popup, modal or text field is open.
  bool menuOpen = false;
  // A left click landed in the scene view this frame.
  bool sceneClicked = false;
  bool sceneRunning = false;
  // The view renders through this player's own camera.
  bool throughPlayerCamera = false;
};

// Decides whether a view holds the cursor. Escape and lost focus release it until the next click in the scene view,
// so returning to the window never grabs the cursor by itself; the other conditions release it only while they hold.
class CursorLock {
public:
  void update(const CursorLockInputs& inputs);

  [[nodiscard]] bool isLocked() const { return m_locked; }

  // Call once for every capture, before anything else withholds its buttons. Drops the mouse motion around a lock
  // change, where the reported position jumps, and while a wanted lock is released, so a freed cursor does not turn
  // the camera. Holds back the left button of the click that took the cursor until it is released.
  void filterCapture(InputSnapshot& snapshot);

private:
  // The window reports the jump one frame after the mode changes, so the capture at the change and the next one.
  static constexpr int capturesDroppedPerChange = 2;

  bool m_wanted = false;
  bool m_released = false;
  bool m_locked = false;
  bool m_maskLeftButton = false;
  int m_capturesToDrop = 0;
};

}

#endif //CURSORLOCK_H
