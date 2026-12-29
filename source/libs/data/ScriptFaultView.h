#ifndef SCRIPTFAULTVIEW_H
#define SCRIPTFAULTVIEW_H

#include "ScriptFaultWire.h"
#include <string>

// The stopped scripts a view was last told about.
class ScriptFaultView {
public:
  // Throws like replication::readScriptFaults, leaving what was held.
  void receive(const net::Message& message)
  {
    m_report = replication::readScriptFaults(message);
  }

  void clear()
  {
    m_report = {};
  }

  [[nodiscard]] const ScriptFaultReport& report() const
  {
    return m_report;
  }

private:
  ScriptFaultReport m_report;
};

namespace scriptFaultText {
  // The player client's one line; empty when nothing is stopped.
  [[nodiscard]] inline std::string clientLine(const ScriptFaultReport& report)
  {
    if (report.faults.empty())
    {
      return {};
    }

    if (report.total > 1)
    {
      return std::to_string(report.total) + " scripts stopped after an error";
    }

    return "Script " + report.faults.front().className + " stopped after an error";
  }
}

#endif //SCRIPTFAULTVIEW_H
