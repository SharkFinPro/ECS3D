#include "InputView.h"

namespace input {

void setView(InputSnapshot& snapshot, const float cursorX, const float cursorY, const ViewRect& rect,
             const std::optional<uuids::uuid>& camera)
{
  snapshot.view.camera = camera ? uuids::to_string(*camera) : std::string();
  snapshot.view.cursorX = cursorX - rect.x;
  snapshot.view.cursorY = cursorY - rect.y;
  snapshot.view.width = rect.width;
  snapshot.view.height = rect.height;
}

void pinToViewCenter(InputSnapshot& snapshot, const ViewRect& rect, const float originX, const float originY)
{
  snapshot.view.cursorX = rect.width / 2.0f;
  snapshot.view.cursorY = rect.height / 2.0f;
  snapshot.mouseX = rect.x + snapshot.view.cursorX - originX;
  snapshot.mouseY = rect.y + snapshot.view.cursorY - originY;
}

replication::InputStatePayload toPayload(const InputSnapshot& snapshot)
{
  return {
    .focused = snapshot.focused,
    .keysPressed = snapshot.keys,
    .keyEvents = snapshot.keyEvents,
    .mouseX = snapshot.mouseX,
    .mouseY = snapshot.mouseY,
    .mouseDeltaX = snapshot.mouseDeltaX,
    .mouseDeltaY = snapshot.mouseDeltaY,
    .scrollY = snapshot.scrollY,
    .buttons = snapshot.buttons,
    .view = snapshot.view
  };
}

}
