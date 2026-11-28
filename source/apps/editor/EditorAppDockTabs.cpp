#include "EditorApp.h"
#include <imgui_internal.h>
#include <cstdint>

namespace
{
bool hideTabBar(TabBarHideGate& gate, ImGuiDockNode* node)
{
  if (node == nullptr || node->Windows.Size != 1 || !gate.shouldHide(reinterpret_cast<std::uintptr_t>(node)))
  {
    return false;
  }

  node->SetLocalFlags(node->LocalFlags | ImGuiDockNodeFlags_HiddenTabBar);

  return true;
}
}

void EditorApp::hideDockTabBars(const DockTreeSides& tree)
{
  const ImGuiWindow* sceneWindow = ImGui::FindWindowByName(m_sceneViewName.c_str());

  hideTabBar(m_sceneTabBarGate, sceneWindow != nullptr ? sceneWindow->DockNode : nullptr);

  hideTabBar(m_toolbarTabBarGate, tree.contentSized.empty() ? nullptr : tree.contentSized.front());
}
