#include "CursorGrab.h"
#include <imgui.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/window/Window.h>
#include <GLFW/glfw3.h>
#include <utility>

namespace input {

CursorGrab::CursorGrab(std::shared_ptr<vke::VulkanEngine> renderer)
  : m_renderer(std::move(renderer))
{}

CursorGrab::~CursorGrab()
{
  set(false);
}

CursorLockInputs CursorGrab::readInputs(const vke::View& sceneView) const
{
  CursorLockInputs inputs;
  inputs.windowFocused = glfwGetWindowAttrib(m_renderer->getWindow()->getWindow(), GLFW_FOCUSED) == GLFW_TRUE;
  inputs.escapePressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  inputs.menuOpen = ImGui::GetIO().WantTextInput
                    || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  inputs.sceneClicked = sceneView.isHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  return inputs;
}

void CursorGrab::set(const bool locked)
{
  if (locked == m_locked)
  {
    return;
  }

  m_locked = locked;

  GLFWwindow* const window = m_renderer->getWindow()->getWindow();
  glfwSetInputMode(window, GLFW_CURSOR, locked ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
  if (glfwRawMouseMotionSupported())
  {
    glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, locked ? GLFW_TRUE : GLFW_FALSE);
  }

  // ImGui still follows the virtual cursor while disabled. Buttons keep being tracked under NoMouse.
  if (ImGui::GetCurrentContext())
  {
    auto& flags = ImGui::GetIO().ConfigFlags;
    flags = locked ? flags | ImGuiConfigFlags_NoMouse : flags & ~ImGuiConfigFlags_NoMouse;
  }
}

}
