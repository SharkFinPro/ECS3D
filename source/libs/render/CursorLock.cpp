#include "CursorLock.h"

namespace input {

void CursorLock::update(const CursorLockInputs& inputs)
{
  m_wanted = inputs.wanted;

  if (!inputs.wanted)
  {
    m_released = false;
  }
  else if (inputs.escapePressed || inputs.focusLost || !inputs.windowFocused)
  {
    m_released = true;
  }
  else if (inputs.sceneClicked && !inputs.menuOpen)
  {
    m_released = false;
  }

  const bool locked = inputs.wanted && !m_released && inputs.windowFocused && !inputs.menuOpen
                      && inputs.sceneRunning && inputs.throughPlayerCamera;

  if (locked && !m_locked && inputs.sceneClicked)
  {
    m_maskLeftButton = true;
  }

  if (locked != m_locked)
  {
    m_locked = locked;
    m_capturesToDrop = capturesDroppedPerChange;
  }
}

void CursorLock::filterCapture(InputSnapshot& snapshot)
{
  const bool drop = m_capturesToDrop > 0 || (m_wanted && !m_locked);

  if (m_capturesToDrop > 0)
  {
    --m_capturesToDrop;
  }

  if (m_maskLeftButton)
  {
    m_maskLeftButton = (snapshot.buttons & mouseButtonLeft) != 0;
    snapshot.buttons &= static_cast<uint8_t>(~mouseButtonLeft);
  }

  if (drop)
  {
    snapshot.mouseDeltaX = 0.0f;
    snapshot.mouseDeltaY = 0.0f;
  }
}

}
