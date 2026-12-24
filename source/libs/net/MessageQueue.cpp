#include "MessageQueue.h"

namespace net {

bool MessageQueue::push(Message message, const int32_t senderId, const std::size_t limitBytes)
{
  const std::size_t cost = message.size() + messageOverheadBytes;

  // The websocket runs on its own thread, so the inbox/outbox are guarded. This is the
  // thread-safety wrinkle that synchronous script calls don't have.
  std::lock_guard lock(m_mutex);

  const auto found = m_waiting.find(senderId);
  const std::size_t used = found == m_waiting.end() ? 0 : found->second.bytes;
  if (cost > limitBytes || used > limitBytes - cost)
  {
    // Left queued, a flooder that reconnects under a new id would add a full allowance every time.
    std::erase_if(m_messages, [senderId](const Entry& entry) { return entry.senderId == senderId; });
    m_waiting.erase(senderId);

    return false;
  }

  auto& waiting = m_waiting[senderId];
  waiting.bytes += cost;
  ++waiting.messages;

  m_messages.push_back(Entry{ std::move(message), senderId });

  return true;
}

bool MessageQueue::pop(Message& message, int32_t& senderId)
{
  std::lock_guard lock(m_mutex);

  if (m_messages.empty())
  {
    return false;
  }

  senderId = m_messages.front().senderId;

  const auto found = m_waiting.find(senderId);
  found->second.bytes -= m_messages.front().message.size() + messageOverheadBytes;
  if (--found->second.messages == 0)
  {
    m_waiting.erase(found);
  }

  message = std::move(m_messages.front().message);
  m_messages.pop_front();

  return true;
}

MessageQueue::Waiting MessageQueue::waiting(const int32_t senderId) const
{
  std::lock_guard lock(m_mutex);

  const auto found = m_waiting.find(senderId);

  return found == m_waiting.end() ? Waiting{} : found->second;
}

std::size_t MessageQueue::senderCount() const
{
  std::lock_guard lock(m_mutex);

  return m_waiting.size();
}

}
