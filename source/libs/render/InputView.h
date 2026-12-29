#ifndef INPUTVIEW_H
#define INPUTVIEW_H
#include "InputCapture.h"


#include <optional>
#include <uuid.h>

namespace input {

// The scene view's rectangle in the same coordinate space as the cursor passed to setView.
struct ViewRect {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
};

// Fills the snapshot's view block: the cursor relative to the rect's top-left corner, the rect's size and
// the scene camera object the view looks through (none leaves the camera empty).
void setView(InputSnapshot& snapshot, float cursorX, float cursorY, const ViewRect& rect,
             const std::optional<uuids::uuid>& camera);

// For a locked cursor, which has no position: puts the mouse and the view cursor at the center of the rect. The
// origin is where the window the mouse position is relative to sits in the rect's coordinate space.
void pinToViewCenter(InputSnapshot& snapshot, const ViewRect& rect, float originX, float originY);

// The inputState message a snapshot is sent as.
[[nodiscard]] replication::InputStatePayload toPayload(const InputSnapshot& snapshot);

}

#endif //INPUTVIEW_H
