#ifndef KEYEVENT_H
#define KEYEVENT_H

// One key going down or up, in the order it happened. Key codes are GLFW's.
struct KeyEvent {
  int key = 0;
  bool down = false;

  [[nodiscard]] bool operator==(const KeyEvent&) const = default;
};

#endif //KEYEVENT_H
