#include "InputCapture.h"
#include "InputFocus.h"
#include "KeyEventLog.h"
#include <imgui.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/window/Window.h>
#include <GLFW/glfw3.h>
#include <utility>

namespace input {

namespace {

// With ImGui multi-viewport on, detached panels are their own GLFW windows (viewports after the main one).
bool detachedWindowFocused()
{
  if (!ImGui::GetCurrentContext() || !(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable))
  {
    return false;
  }

  const auto& viewports = ImGui::GetPlatformIO().Viewports;
  for (int i = 1; i < viewports.Size; ++i)
  {
    const auto handle = static_cast<GLFWwindow*>(viewports[i]->PlatformHandle);
    if (handle && glfwGetWindowAttrib(handle, GLFW_FOCUSED) == GLFW_TRUE)
    {
      return true;
    }
  }

  return false;
}

// GLFW_MOUSE_BUTTON_{LEFT,RIGHT,MIDDLE} and ImGui's buttons are both 0/1/2; this packs them into the MouseButtonBit
// mask. ImGui spreads a press and release from one poll over two frames, so a quick click is not lost, which
// reading the window's state would do.
uint8_t heldButtons(const vke::Window& window)
{
  const bool hasImGui = ImGui::GetCurrentContext() != nullptr;
  uint8_t buttons = 0;

  for (int button = 0; button < 3; ++button)
  {
    if (hasImGui ? ImGui::GetIO().MouseDown[button] : window.buttonIsPressed(button))
    {
      buttons |= static_cast<uint8_t>(1u << button);
    }
  }

  return buttons;
}

}

InputSnapshot capture(const vke::VulkanEngine& renderer, std::vector<KeyEvent> keyEvents)
{
  InputSnapshot snapshot;

  const auto window = renderer.getWindow();
  if (!window)
  {
    return snapshot;
  }

  const bool focused = anyWindowFocused(glfwGetWindowAttrib(window->getWindow(), GLFW_FOCUSED) == GLFW_TRUE,
                                        detachedWindowFocused());

  // Poll the exposed keys. The window only reports a key as pressed while it has focus, so this naturally goes
  // quiet when the user tabs away.
  for (const auto& [low, high] : exposedKeys)
  {
    for (int key = low; key <= high; ++key)
    {
      if (window->keyIsPressed(key))
      {
        snapshot.keys.push_back(key);
      }
    }
  }

  snapshot.keyEvents = std::move(keyEvents);

  // Mouse: absolute cursor position, this frame's movement (current - previous cursor, both cached by
  // the window each frame), the vertical scroll accumulated this frame, and the button state as a mask.
  double cursorX = 0.0, cursorY = 0.0;
  window->getCursorPos(cursorX, cursorY);
  snapshot.mouseX = static_cast<float>(cursorX);
  snapshot.mouseY = static_cast<float>(cursorY);

  double prevX = 0.0, prevY = 0.0;
  window->getPreviousCursorPos(prevX, prevY);
  snapshot.mouseDeltaX = static_cast<float>(cursorX - prevX);
  snapshot.mouseDeltaY = static_cast<float>(cursorY - prevY);

  snapshot.scrollY = static_cast<float>(window->getScroll());

  snapshot.buttons = heldButtons(*window);

  applyFocus(snapshot, focused);

  return snapshot;
}

}
