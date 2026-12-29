#ifndef SCRIPTFAULTVIEW_H
#define SCRIPTFAULTVIEW_H

#include "ScriptFaultWire.h"
#include <algorithm>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <uuid.h>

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

  // Null when that script is not listed as stopped.
  [[nodiscard]] const ScriptFault* faultOf(const uuids::uuid& owner, const std::string_view className) const
  {
    const auto it = std::ranges::find_if(m_report.faults, [&](const ScriptFault& fault) {
      return fault.owner == owner && fault.className == className;
    });

    return it == m_report.faults.end() ? nullptr : &*it;
  }

  [[nodiscard]] const ScriptFaultReport& report() const
  {
    return m_report;
  }

private:
  ScriptFaultReport m_report;
};

namespace scriptFaultText {
  struct Owner {
    std::string name;
    bool isScene = false;
  };

  using OwnerLookup = std::function<Owner(const uuids::uuid&)>;

  // " in <method>: <message>", or " after an error" for a view that was sent neither.
  [[nodiscard]] inline std::string cause(const ScriptFault& fault)
  {
    if (fault.method.empty())
    {
      return " after an error";
    }

    return " in " + fault.method + (fault.message.empty() ? std::string() : ": " + fault.message);
  }

  [[nodiscard]] inline std::string inspectorLine(const ScriptFault& fault)
  {
    return "Stopped" + cause(fault);
  }

  // The Inspector's line for one script class on several selected objects; empty when it runs on all of them.
  [[nodiscard]] inline std::string selectionLine(const ScriptFaultView& view,
                                                 const std::span<const uuids::uuid> objects,
                                                 const std::string_view className, const OwnerLookup& ownerOf)
  {
    const ScriptFault* first = nullptr;
    std::size_t stopped = 0;

    for (const auto& object : objects)
    {
      if (const auto* fault = view.faultOf(object, className))
      {
        first = first ? first : fault;
        ++stopped;
      }
    }

    return first ? "Stopped on " + std::to_string(stopped) + " of " + std::to_string(objects.size()) + " objects. '" +
                     ownerOf(first->owner).name + "' stopped" + cause(*first)
                 : std::string();
  }

  [[nodiscard]] inline std::string problemLine(const ScriptFault& fault, const Owner& owner)
  {
    return std::string("[Error] ") + (owner.isScene ? "Scene script '" : "Script '") + fault.className +
           (owner.isScene ? "' in scene '" : "' on '") + owner.name + "' stopped" + cause(fault);
  }

  [[nodiscard]] inline std::vector<std::string> problemLines(const ScriptFaultReport& report,
                                                             const OwnerLookup& ownerOf)
  {
    std::vector<std::string> lines;
    lines.reserve(report.faults.size() + 1);

    for (const auto& fault : report.faults)
    {
      lines.push_back(problemLine(fault, ownerOf(fault.owner)));
    }

    if (report.total > report.faults.size())
    {
      const auto unlisted = report.total - report.faults.size();
      lines.push_back("[Error] " + std::to_string(unlisted) +
                      (unlisted == 1 ? " more stopped script is not listed" : " more stopped scripts are not listed"));
    }

    return lines;
  }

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
