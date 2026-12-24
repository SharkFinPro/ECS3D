#ifndef BADMESSAGELIMITER_H
#define BADMESSAGELIMITER_H

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Only an offense counts toward disconnect. A refusal is one an honest editor can cause, by racing another edit.
enum class BadMessageSeverity { refusal, offense };

struct BadMessageVerdict {
  std::vector<std::string> lines;
  bool disconnect = false;
};

// Decides how much of each connection's bad messages reaches the log, and when a connection has sent enough to be
// dropped. Every line, over all connections, also passes a shared cap, so reconnecting does not buy more of them.
// Disconnect lines have their own cap, so a flood of other lines cannot hide that a connection was dropped.
class BadMessageLimiter {
public:
  using TimePoint = std::chrono::steady_clock::time_point;

  static constexpr int fullLinesPerConnection = 5;
  static constexpr int linesPerWindow = 60;
  static constexpr int disconnectLinesPerWindow = 60;
  static constexpr std::size_t offensesPerWindow = 500;
  static constexpr auto window = std::chrono::seconds(60);
  static constexpr std::size_t maxReasonLength = 200;

  [[nodiscard]] BadMessageVerdict report(const int32_t connId, const std::string_view reason,
                                         const BadMessageSeverity severity, const TimePoint now)
  {
    BadMessageVerdict verdict;
    auto& connection = m_connections[connId];
    if (connection.cutOff)
    {
      return verdict;
    }

    rollWindow(now, verdict.lines);

    const auto text = printable(reason);
    if (severity == BadMessageSeverity::offense && overOffenseLimit(connection, now))
    {
      connection.cutOff = true;
      connection.pending = 0;
      emitDisconnect("Disconnecting " + name(connId) + ": more than " + std::to_string(offensesPerWindow)
                     + " bad messages in 60 seconds. Latest: " + text, verdict.lines);
      verdict.disconnect = true;
      return verdict;
    }

    record(connId, connection, text, now, verdict.lines);
    return verdict;
  }

  // For a dropped connection: the lines still owed for it.
  [[nodiscard]] std::vector<std::string> forget(const int32_t connId, const TimePoint now)
  {
    std::vector<std::string> lines;
    const auto found = m_connections.find(connId);
    if (found == m_connections.end())
    {
      return lines;
    }

    if (found->second.pending > 0)
    {
      rollWindow(now, lines);
      emit(summary(connId, found->second), found->second.pending, lines);
    }

    m_connections.erase(found);
    return lines;
  }

  // True once report asked for this connection to be disconnected.
  [[nodiscard]] bool isCutOff(const int32_t connId) const
  {
    const auto found = m_connections.find(connId);
    return found != m_connections.end() && found->second.cutOff;
  }

private:
  struct Connection {
    int fullLines = 0;
    std::size_t pending = 0;
    std::string latest;
    TimePoint lastLine;
    std::deque<TimePoint> offenses;
    bool cutOff = false;
  };

  std::unordered_map<int32_t, Connection> m_connections;

  TimePoint m_windowStart;
  int m_windowLines = 0;
  int m_windowDisconnects = 0;
  std::size_t m_foldedDisconnects = 0;
  std::size_t m_folded = 0;
  std::string m_latestFolded;

  [[nodiscard]] static std::string name(const int32_t connId)
  {
    return "connection " + std::to_string(connId);
  }

  // A reason can quote what the client sent, so it is cut short and kept to one line.
  [[nodiscard]] static std::string printable(const std::string_view reason)
  {
    std::string text(reason.substr(0, maxReasonLength));
    std::ranges::replace_if(text, [](const char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }, '?');
    return text;
  }

  [[nodiscard]] static std::string summary(const int32_t connId, const Connection& connection)
  {
    return std::to_string(connection.pending) + " more bad message(s) from " + name(connId)
           + " since the last line. Latest: " + connection.latest;
  }

  [[nodiscard]] static bool overOffenseLimit(Connection& connection, const TimePoint now)
  {
    auto& offenses = connection.offenses;
    offenses.push_back(now);
    while (now - offenses.front() >= window)
    {
      offenses.pop_front();
    }

    return offenses.size() > offensesPerWindow;
  }

  void record(const int32_t connId, Connection& connection, const std::string& reason, const TimePoint now,
              std::vector<std::string>& lines)
  {
    if (connection.fullLines < fullLinesPerConnection)
    {
      ++connection.fullLines;
      connection.lastLine = now;
      emit("Bad message from " + name(connId) + ": " + reason, 1, lines);
      return;
    }

    ++connection.pending;
    connection.latest = reason;
    if (now - connection.lastLine < window)
    {
      return;
    }

    connection.lastLine = now;
    emit(summary(connId, connection), connection.pending, lines);
    connection.pending = 0;
  }

  // count is how many messages the line stands for, should the shared cap fold it away.
  void emit(const std::string& line, const std::size_t count, std::vector<std::string>& lines)
  {
    if (m_windowLines < linesPerWindow)
    {
      ++m_windowLines;
      lines.push_back(line);
      return;
    }

    m_folded += count;
    m_latestFolded = line;
  }

  void emitDisconnect(const std::string& line, std::vector<std::string>& lines)
  {
    if (m_windowDisconnects < disconnectLinesPerWindow)
    {
      ++m_windowDisconnects;
      lines.push_back(line);
      return;
    }

    ++m_foldedDisconnects;
  }

  void rollWindow(const TimePoint now, std::vector<std::string>& lines)
  {
    if (now - m_windowStart < window)
    {
      return;
    }

    if (m_folded > 0)
    {
      lines.push_back(std::to_string(m_folded) + " bad message(s) were left out of the log by the limit of "
                      + std::to_string(linesPerWindow) + " lines a minute. Latest: " + m_latestFolded);
    }

    if (m_foldedDisconnects > 0)
    {
      lines.push_back(std::to_string(m_foldedDisconnects) + " more connection(s) were disconnected for bad messages.");
    }

    m_windowStart = now;
    m_windowLines = 0;
    m_windowDisconnects = 0;
    m_foldedDisconnects = 0;
    m_folded = 0;
  }
};

#endif //BADMESSAGELIMITER_H
