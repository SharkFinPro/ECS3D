#ifndef KEYEVENTLOG_H
#define KEYEVENTLOG_H

#include <KeyEvent.h>
#include <Replication.h>
#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace input {

struct KeyRange {
  int first;
  int last;
};

// The GLFW keys the ScriptBridge Key enum exposes: space, 0-9, A-Z, Escape, Enter, Tab, Backspace, the arrows,
// F1, F4-F9, F12 and both shift, control and alt keys. The apps bind F2, F3, F10 and F11.
inline constexpr std::array<KeyRange, 10> exposedKeys{{ { 32, 32 }, { 48, 57 }, { 65, 90 }, { 256, 259 },
                                                        { 262, 265 }, { 290, 290 }, { 293, 298 }, { 301, 301 },
                                                        { 340, 342 }, { 344, 346 } }};

// GLFW's key actions; a repeat is neither.
inline constexpr int keyActionRelease = 0;
inline constexpr int keyActionPress = 1;

[[nodiscard]] inline bool isExposedKey(const int key)
{
  return std::any_of(exposedKeys.begin(), exposedKeys.end(), [key](const KeyRange& range) {
    return key >= range.first && key <= range.last;
  });
}

// The presses and releases of exposed keys since the last take, oldest first.
class KeyEventLog {
public:
  void record(const int key, const int action)
  {
    const bool edge = action == keyActionPress || action == keyActionRelease;
    if (edge && isExposedKey(key) && m_events.size() < replication::maxKeyEvents)
    {
      m_events.push_back({ key, action == keyActionPress });
    }
  }

  [[nodiscard]] std::vector<KeyEvent> take()
  {
    return std::exchange(m_events, {});
  }

private:
  std::vector<KeyEvent> m_events;
};

}

#endif //KEYEVENTLOG_H
