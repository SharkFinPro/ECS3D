#include "EditorApp.h"
#include <imgui_internal.h>
#include <cstdint>

namespace
{
void addNodeFlags(TabBarHideGate& gate, ImGuiDockNode* node, const std::uint32_t generation,
                  const ImGuiDockNodeFlags flags, const bool singleWindowOnly)
{
  if (node == nullptr || (singleWindowOnly && node->Windows.Size != 1) ||
      !gate.shouldHide(static_cast<std::uint32_t>(node->ID), generation))
  {
    return;
  }

  node->SetLocalFlags(node->LocalFlags | flags);
}

ImGuiDockNode* dockNodeOf(const char* windowName)
{
  const ImGuiWindow* window = ImGui::FindWindowByName(windowName);

  return window != nullptr ? window->DockNode : nullptr;
}
}

void EditorApp::hideDockTabBars(const DockTreeSides& tree)
{
  addNodeFlags(m_sceneTabBarGate, dockNodeOf(m_sceneViewName.c_str()), m_dockGeneration,
               ImGuiDockNodeFlags_HiddenTabBar, true);

  addNodeFlags(m_inspectorNodeGate, dockNodeOf("Inspector"), m_dockGeneration, ImGuiDockNodeFlags_NoCloseButton,
               false);

  addNodeFlags(m_toolbarTabBarGate, tree.contentSized.empty() ? nullptr : tree.contentSized.front(),
               m_dockGeneration, ImGuiDockNodeFlags_HiddenTabBar, true);
}
