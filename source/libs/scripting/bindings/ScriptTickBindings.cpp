#include "ScriptTickBindings.h"
#include <Log.h>
#include <exception>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {
  // A script can add or cancel a timer from a thread of its own while the tick reads.
  std::mutex needsMutex;

  // Only instances that need something are listed.
  std::unordered_map<ScriptInstanceHandle, int> needsByHandle;
}

ScriptTickBindings ScriptTickBindingsProvider::getBindings()
{
  return ScriptTickBindings {
    .setTickNeeds = &bindSetTickNeeds
  };
}

bool ScriptTickBindingsProvider::needsTick(const ScriptInstanceHandle handle, const TickNeed need)
{
  const std::scoped_lock lock(needsMutex);
  const auto it = needsByHandle.find(handle);
  return it != needsByHandle.end() && (it->second & static_cast<int>(need)) != 0;
}

void ScriptTickBindingsProvider::bindSetTickNeeds(const int handle, const int needs)
{
  // Called from managed code, so no exception may escape.
  try
  {
    const std::scoped_lock lock(needsMutex);
    if (needs == 0)
    {
      needsByHandle.erase(handle);
      return;
    }

    needsByHandle[handle] = needs;
  }
  catch (const std::exception& ex)
  {
    Log::error(LogCategory::script, std::string("Recording a script's tick needs failed: ") + ex.what());
  }
}
