#include "ScriptFaultBindings.h"
#include <mutex>
#include <utility>

namespace {
  // A script thread can report while the tick thread takes.
  std::mutex reportsMutex;
  std::vector<ScriptFault> reports;
}

ScriptFaultBindings ScriptFaultBindingsProvider::getBindings()
{
  return ScriptFaultBindings {
    .report = &bindReport
  };
}

std::vector<ScriptFault> ScriptFaultBindingsProvider::take()
{
  const std::scoped_lock lock(reportsMutex);
  return std::exchange(reports, {});
}

void ScriptFaultBindingsProvider::bindReport(const char* uuid, const char* className, const char* method,
                                             const char* message)
{
  // Called from managed code across the unmanaged boundary - no exception may escape.
  try
  {
    if (!uuid || !className || !method || !message)
    {
      return;
    }

    const auto owner = uuids::uuid::from_string(uuid);
    if (!owner)
    {
      return;
    }

    ScriptFault fault{ *owner, replication::boundedFaultText(className, replication::maxFaultClassNameBytes),
                       replication::boundedFaultText(method, replication::maxFaultMethodBytes),
                       replication::boundedFaultText(message, replication::maxFaultMessageBytes) };

    const std::scoped_lock lock(reportsMutex);
    reports.push_back(std::move(fault));
  }
  catch (...)
  {
  }
}
