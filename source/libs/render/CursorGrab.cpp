#include "CursorGrab.h"
#include <imgui.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/window/Window.h>
#include <GLFW/glfw3.h>
#include <utility>

namespace input {

namespace {

// Latched as events arrive, since the engine waits for events inside render() while minimized, and a loss can come
// and go there unseen. GLFW callbacks carry no context of their own.
bool s_focusLost = false;
GLFWwindowfocusfun s_previousFocusCallback = nullptr;

void onWindowFocus(GLFWwindow* window, const int focused)
{
  if (focused == GLFW_FALSE)
  {
    s_focusLost = true;
  }

  if (s_previousFocusCallback)
  {
    s_previousFocusCallback(window, focused);
  }
}

}

CursorGrab::CursorGrab(std::shared_ptr<vke::VulkanEngine> renderer)
  : m_renderer(std::move(renderer))
{
  const auto window = m_renderer->getWindow();
  s_focusLost = false;
  // ImGui installed its own callback with the engine, so this one runs it.
  s_previousFocusCallback = glfwSetWindowFocusCallback(window->getWindow(), onWindowFocus);
  m_windowStateListener = window->on<vke::WindowStateEvent>([](const vke::WindowStateEvent& event) {
    if (event.minimized)
    {
      s_focusLost = true;
    }
  });
}

CursorGrab::~CursorGrab()
{
  set(false);
  m_renderer->getWindow()->removeListener(m_windowStateListener);
  glfwSetWindowFocusCallback(m_renderer->getWindow()->getWindow(), s_previousFocusCallback);
}

CursorLockInputs CursorGrab::readInputs(const vke::View& sceneView) const
{
  CursorLockInputs inputs;
  inputs.windowFocused = glfwGetWindowAttrib(m_renderer->getWindow()->getWindow(), GLFW_FOCUSED) == GLFW_TRUE;
  inputs.focusLost = std::exchange(s_focusLost, false);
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
