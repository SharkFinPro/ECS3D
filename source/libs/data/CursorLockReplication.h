#ifndef CURSORLOCKREPLICATION_H
#define CURSORLOCKREPLICATION_H

#include <Protocol.h>
#include <cstdint>
#include <functional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace replication {
  // server -> view: whether scripts want the view's cursor locked (MessageType::cursorLock).
  [[nodiscard]] net::Message buildCursorLock(bool locked);

  // Throws net::MessageError unless the payload is a single byte holding 0 or 1.
  [[nodiscard]] bool readCursorLock(const net::Message& message);
}

// Which connections have been told to lock the cursor. A connection starts out unlocked.
class CursorLockRoster {
public:
  struct Change {
    int32_t connId = 0;
    bool locked = false;
  };

  // The connections whose state differs from what they were last told, recording it as told.
  [[nodiscard]] std::vector<Change> update(const std::vector<int32_t>& connections,
                                           const std::function<bool(int32_t)>& wantsLock);

  void forget(int32_t connId);

private:
  std::unordered_set<int32_t> m_locked;
};

#endif //CURSORLOCKREPLICATION_H
