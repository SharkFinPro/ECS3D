#ifndef CHECKSUMSCHEDULE_H
#define CHECKSUMSCHEDULE_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <unordered_map>

// When an edit server sends project checksums, and which snapshot requests it answers. Pure, so the clock is passed in.

inline constexpr auto checksumQuietPeriod = std::chrono::seconds(2);
// Constant editing still gets checked.
inline constexpr auto checksumMaxWait = std::chrono::seconds(10);
inline constexpr auto checksumRepeatDelay = std::chrono::seconds(2);
inline constexpr auto snapshotRequestInterval = std::chrono::seconds(5);

// One checksum once the edits go quiet, then a second one, since a view asks only after two mismatches. A project
// nobody edits sends nothing.
class ChecksumSchedule {
public:
  using Time = std::chrono::steady_clock::time_point;

  void noteEdit(const Time now) noexcept
  {
    if (!m_firstUnsent)
    {
      m_firstUnsent = now;
    }

    m_lastEdit = now;
    m_repeatAt.reset();
  }

  // True when a checksum is due; the caller sends it.
  [[nodiscard]] bool poll(const Time now) noexcept
  {
    if (m_firstUnsent)
    {
      if (now - m_lastEdit < checksumQuietPeriod && now - *m_firstUnsent < checksumMaxWait)
      {
        return false;
      }

      m_firstUnsent.reset();
      m_repeatAt = now + checksumRepeatDelay;
      return true;
    }

    if (!m_repeatAt || now < *m_repeatAt)
    {
      return false;
    }

    m_repeatAt.reset();
    return true;
  }

private:
  std::optional<Time> m_firstUnsent;
  std::optional<Time> m_repeatAt;
  Time m_lastEdit{};
};

struct SnapshotRequestPlan {
  bool answer = false;
  bool warnDrop = false;

  [[nodiscard]] constexpr bool operator==(const SnapshotRequestPlan&) const noexcept = default;
};

// A snapshot costs a whole project, so each allowed connection gets one per snapshotRequestInterval. Extra requests
// are dropped and logged once per connection.
class SnapshotRequestLimiter {
public:
  using Time = std::chrono::steady_clock::time_point;

  [[nodiscard]] SnapshotRequestPlan admit(const int32_t connId, const bool allowed, const Time now)
  {
    if (!allowed)
    {
      return {};
    }

    const auto [entry, first] = m_connections.try_emplace(connId, Connection{ now, false });
    auto& connection = entry->second;
    if (first || now - connection.answered >= snapshotRequestInterval)
    {
      connection.answered = now;
      return { true, false };
    }

    const bool warn = !connection.warned;
    connection.warned = true;
    return { false, warn };
  }

  void forget(const int32_t connId)
  {
    m_connections.erase(connId);
  }

private:
  struct Connection {
    Time answered;
    bool warned = false;
  };

  std::unordered_map<int32_t, Connection> m_connections;
};

#endif //CHECKSUMSCHEDULE_H
