#ifndef SCRIPTFAULTFEED_H
#define SCRIPTFAULTFEED_H

#include <ScriptFaultWire.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Sends the stopped scripts to views: to all of them when the list changes, at most once an interval, and to a
// joiner. mayReadText says which connections get the method and message, and send takes (connections, message).
class ScriptFaultFeed {
public:
  static constexpr std::chrono::milliseconds minInterval{ 250 };

  // To be called again and again: a change held back by the interval goes out on a later call.
  template <typename MayReadText, typename Send>
  void publish(const std::vector<ScriptFault>& faults, const std::chrono::steady_clock::time_point now,
               const std::vector<int32_t>& connections, MayReadText&& mayReadText, Send&& send)
  {
    if (!changed(faults) || (m_sentAt && now - *m_sentAt < minInterval))
    {
      return;
    }

    m_sentAt = now;
    m_total = faults.size();
    const auto listed = std::min(faults.size(), replication::maxScriptFaults);
    m_listed.assign(faults.begin(), faults.begin() + static_cast<std::ptrdiff_t>(listed));
    deliver(connections, mayReadText, send);
  }

  // Sends the joiner what the other views were last sent, so a later publish() is right for all of them. A view
  // starts with an empty list, so an empty one is not sent.
  template <typename MayReadText, typename Send>
  void greet(const int32_t connId, MayReadText&& mayReadText, Send&& send) const
  {
    if (m_total > 0)
    {
      deliver(std::vector{ connId }, mayReadText, send);
    }
  }

private:
  std::optional<std::chrono::steady_clock::time_point> m_sentAt;
  std::size_t m_total = 0;
  std::vector<ScriptFault> m_listed;

  [[nodiscard]] bool changed(const std::vector<ScriptFault>& faults) const
  {
    return faults.size() != m_total || !std::equal(m_listed.begin(), m_listed.end(), faults.begin());
  }

  template <typename MayReadText, typename Send>
  void deliver(const std::vector<int32_t>& connections, MayReadText& mayReadText, Send& send) const
  {
    std::vector<int32_t> readers;
    std::vector<int32_t> others;
    for (const auto connId : connections)
    {
      (mayReadText(connId) ? readers : others).push_back(connId);
    }

    if (!readers.empty())
    {
      send(readers, replication::buildScriptFaults(m_listed, m_total, true));
    }

    if (!others.empty())
    {
      send(others, replication::buildScriptFaults(m_listed, m_total, false));
    }
  }
};

#endif //SCRIPTFAULTFEED_H
