#include "KeyEventRecorder.h"
#include <VulkanEngine/VulkanEngine.h>
#include <utility>

namespace input {

static_assert(GLFW_RELEASE == keyActionRelease);
static_assert(GLFW_PRESS == keyActionPress);

KeyEventRecorder::KeyEventRecorder(std::shared_ptr<vke::VulkanEngine> renderer)
  : m_renderer(std::move(renderer))
{
  // Capture only `this`: the window owns the listener, so holding the renderer too would make a cycle.
  m_listener = m_renderer->getWindow()->on<vke::KeyCallbackEvent>([this](const vke::KeyCallbackEvent& event) {
    m_log.record(event.key, event.action);
  });
}

KeyEventRecorder::~KeyEventRecorder()
{
  m_renderer->getWindow()->removeListener(m_listener);
}

std::vector<KeyEvent> KeyEventRecorder::take()
{
  return m_log.take();
}

}
