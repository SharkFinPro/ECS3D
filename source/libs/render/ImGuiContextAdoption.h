#ifndef IMGUICONTEXTADOPTION_H
#define IMGUICONTEXTADOPTION_H

#include <imgui.h>
#include <imgui_internal.h>

// VulkanEngine and each executable link their own copy of ImGui and share only the context. The engine's copy
// fills its own word-wrap tables; without these, wrapped text drawn by the executable breaks inside words.
inline void adoptImGuiContext(ImGuiContext* context)
{
  ImGui::SetCurrentContext(context);
  ImTextInitClassifiers();
}

#endif
