#ifndef MODALPOPUPS_H
#define MODALPOPUPS_H

#include <imgui.h>

// For a modal that asks to open every frame it is wanted. It waits while another popup is open at this level, so
// it never closes the unsaved-changes prompt, and comes up once that is answered.
inline void openModalWhenClear(const char* name)
{
  ImGui::OpenPopup(name, ImGuiPopupFlags_NoOpenOverExistingPopup);
}

// Whether Enter confirms the current modal. A held key does not, nor the press that dismissed the popup above it
// on the frame this one comes up.
[[nodiscard]] inline bool modalConfirmKeyPressed()
{
  return !ImGui::IsWindowAppearing() && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
}

#endif //MODALPOPUPS_H
