#ifndef SCRIPTFAULTFEED_H
#define SCRIPTFAULTFEED_H

#include <ScriptFaultWire.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// Sends the stopped scripts to views: to all of them when the list changes, and to a joiner. mayReadText says which
// connections get the method and message, and send takes (connections, message).
class ScriptFaultFeed {
public:
  template <typename MayReadText, typename Send>
  void publish(const std::vector<ScriptFault>& faults, const std::vector<int32_t>& connections,
               MayReadText&& mayReadText, Send&& send)
  {
    if (!changed(faults))
    {
      return;
    }

    m_total = faults.size();
    m_listed.assign(faults.begin(), faults.begin() + static_cast<std::ptrdiff_t>(listed(faults)));
    deliver(faults, connections, mayReadText, send);
  }

  // A view starts with an empty list, so nothing is sent when no script is stopped.
  template <typename MayReadText, typename Send>
  static void greet(const std::vector<ScriptFault>& faults, const int32_t connId, MayReadText&& mayReadText,
                    Send&& send)
  {
    if (!faults.empty())
    {
      deliver(faults, std::vector{ connId }, mayReadText, send);
    }
  }

private:
  std::size_t m_total = 0;
  std::vector<ScriptFault> m_listed;

  [[nodiscard]] static std::size_t listed(const std::vector<ScriptFault>& faults)
  {
    return std::min(faults.size(), replication::maxScriptFaults);
  }

  [[nodiscard]] bool changed(const std::vector<ScriptFault>& faults) const
  {
    return faults.size() != m_total || !std::equal(m_listed.begin(), m_listed.end(), faults.begin());
  }

  template <typename MayReadText, typename Send>
  static void deliver(const std::vector<ScriptFault>& faults, const std::vector<int32_t>& connections,
                      MayReadText& mayReadText, Send& send)
  {
    std::vector<int32_t> readers;
    std::vector<int32_t> others;
    for (const auto connId : connections)
    {
      (mayReadText(connId) ? readers : others).push_back(connId);
    }

    if (!readers.empty())
    {
      send(readers, replication::buildScriptFaults(faults, true));
    }

    if (!others.empty())
    {
      send(others, replication::buildScriptFaults(faults, false));
    }
  }
};

#endif //SCRIPTFAULTFEED_H
