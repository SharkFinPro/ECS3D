#ifndef INPUTFOCUS_H
#define INPUTFOCUS_H

#include "InputCapture.h"

namespace input {

// The app has focus when its main window or any detached panel window does.
[[nodiscard]] bool anyWindowFocused(bool mainFocused, bool detachedFocused);

// GLFW reports the cursor, buttons and scroll while a window is unfocused; an unfocused capture must not
// carry them, nor any key: the server releases everything when focus goes.
void applyFocus(InputSnapshot& snapshot, bool focused);

// Whether the editor's UI keeps the keys from the game. ImGui wants the keyboard while any item is active, so a
// mouse button held on the scene view sets wantCaptureKeyboard too.
[[nodiscard]] bool uiOwnsKeyboard(bool wantTextInput, bool wantCaptureKeyboard, bool sceneFocused);

}

#endif //INPUTFOCUS_H
