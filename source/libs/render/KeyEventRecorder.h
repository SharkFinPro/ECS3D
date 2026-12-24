#ifndef KEYEVENTRECORDER_H
#define KEYEVENTRECORDER_H

#include "KeyEventLog.h"
#include <VulkanEngine/components/window/Window.h>
#include <memory>
#include <vector>

namespace vke {
  class VulkanEngine;
}

namespace input {

// Listens to the window's key events, so a key pressed and released within one frame is still seen.
class KeyEventRecorder {
public:
  explicit KeyEventRecorder(std::shared_ptr<vke::VulkanEngine> renderer);

  ~KeyEventRecorder();

  KeyEventRecorder(const KeyEventRecorder&) = delete;

  KeyEventRecorder& operator=(const KeyEventRecorder&) = delete;

  // Call every frame, even when the events are not wanted, so none shows up late.
  [[nodiscard]] std::vector<KeyEvent> take();

private:
  std::shared_ptr<vke::VulkanEngine> m_renderer;
  KeyEventLog m_log;
  vke::EventListener<vke::KeyCallbackEvent> m_listener;
};

}

#endif //KEYEVENTRECORDER_H
