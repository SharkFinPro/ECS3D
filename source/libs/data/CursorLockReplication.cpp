#include "CursorLockReplication.h"

namespace replication {
  net::Message buildCursorLock(const bool locked)
  {
    net::Message message(net::MessageType::cursorLock);
    message.write(static_cast<uint8_t>(locked ? 1 : 0));
    return message;
  }

  bool readCursorLock(const net::Message& message)
  {
    net::MessageReader reader(message);
    const auto value = reader.read<uint8_t>();

    if (reader.remaining() != 0 || value > 1)
    {
      throw net::MessageError("Refused a malformed cursorLock message");
    }

    return value == 1;
  }
}

std::vector<CursorLockRoster::Change> CursorLockRoster::update(const std::vector<int32_t>& connections,
                                                               const std::function<bool(int32_t)>& wantsLock)
{
  std::vector<Change> changes;

  for (const auto connId : connections)
  {
    const bool locked = wantsLock(connId);
    if (locked == m_locked.contains(connId))
    {
      continue;
    }

    if (locked)
    {
      m_locked.insert(connId);
    }
    else
    {
      m_locked.erase(connId);
    }

    changes.push_back({ connId, locked });
  }

  return changes;
}

void CursorLockRoster::forget(const int32_t connId)
{
  m_locked.erase(connId);
}
