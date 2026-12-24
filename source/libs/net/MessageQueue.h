#ifndef MESSAGEQUEUE_H
#define MESSAGEQUEUE_H

#include <Protocol.h>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <mutex>
#include <unordered_map>

namespace net {

class MessageQueue {
public:
  // Added to each message's payload size, so a flood of empty messages counts against a limit too.
  static constexpr std::size_t messageOverheadBytes = 64;
  static constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();

  struct Waiting {
    std::size_t bytes = 0;
    std::size_t messages = 0;
  };

  // senderId is the stable connection id of the message's origin (server inbox); it is 0 where there is
  // no distinct sender (the client inbox has a single peer). Returns false when the sender's waiting bytes
  // would pass limitBytes: it is to be dropped, so everything it has waiting is discarded too.
  bool push(Message message, int32_t senderId = 0, std::size_t limitBytes = unlimited);

  [[nodiscard]] bool pop(Message& message, int32_t& senderId);

  [[nodiscard]] Waiting waiting(int32_t senderId) const;

  // How many senders have something waiting.
  [[nodiscard]] std::size_t senderCount() const;

private:
  struct Entry {
    Message message;
    int32_t senderId = 0;
  };

  mutable std::mutex m_mutex;

  std::deque<Entry> m_messages;

  // Only senders with something waiting have an entry.
  std::unordered_map<int32_t, Waiting> m_waiting;
};

}



#endif //MESSAGEQUEUE_H
