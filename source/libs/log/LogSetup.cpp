#include "LogSetup.h"
#include "Log.h"
#include "LogSlot.h"
#include "UserDataDirectory.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {
  std::filesystem::path absoluteOrSelf(const std::filesystem::path& file)
  {
    std::error_code error;
    auto absolute = std::filesystem::absolute(file, error);

    return error ? file : absolute;
  }

  LogSlot& heldSlot()
  {
    static LogSlot slot;

    return slot;
  }

  // The logs this process locked by path, outside a slot.
  std::vector<std::pair<std::filesystem::path, std::shared_ptr<void>>>& heldLogs()
  {
    static std::vector<std::pair<std::filesystem::path, std::shared_ptr<void>>> logs;

    return logs;
  }

  bool isSameLock(std::filesystem::path held, std::filesystem::path wanted)
  {
    held += ".lock";
    wanted += ".lock";

    std::error_code error;

    return std::filesystem::equivalent(held, wanted, error);
  }

  bool holdsLockFor(const std::filesystem::path& file)
  {
    if (heldSlot().holdsLock() && isSameLock(heldSlot().file(), file))
    {
      return true;
    }

    return std::ranges::any_of(heldLogs(), [&file](const auto& held) { return isSameLock(held.first, file); });
  }

  // Whether this process may move and delete the log: not when another one holds its lock. Where no lock
  // can be made at all it does. A lock taken here is returned in lock, to be kept if the sink opens.
  bool ownsLogFile(const std::filesystem::path& file, std::shared_ptr<void>& lock)
  {
    if (holdsLockFor(file))
    {
      return true;
    }

    bool heldElsewhere = false;
    lock = lockLogFile(file, heldElsewhere);

    return !heldElsewhere;
  }

  std::shared_ptr<FileSink> openSink(const std::filesystem::path& file, LogSlot slot)
  {
    FileSinkOptions options;
    std::shared_ptr<void> lock;
    if (!slot.holdsLock())
    {
      options.owner = ownsLogFile(file, lock);
    }

    auto sink = std::make_shared<FileSink>(file, options);
    if (!sink->isOpen())
    {
      return nullptr;
    }

    if (slot.holdsLock())
    {
      heldSlot() = std::move(slot);
    }

    if (lock)
    {
      heldLogs().emplace_back(file, std::move(lock));
    }

    return sink;
  }

  // Leaked, so it can still be read however late the exit handler runs.
  std::weak_ptr<FileSink>& sinkToFinish()
  {
    static auto* sink = new std::weak_ptr<FileSink>();

    return *sink;
  }

  void finishSinkAtExit()
  {
    try
    {
      if (const auto sink = sinkToFinish().lock())
      {
        sink->finish();
      }
    }
    catch (...)
    {
    }
  }

  // Log never destroys its sinks, so without this the lines still queued at exit would be lost.
  void finishAtExit(const std::shared_ptr<FileSink>& sink)
  {
    sinkToFinish() = sink;

    static const int registered = std::atexit(finishSinkAtExit);
    static_cast<void>(registered);
  }
}

int currentLogSlot()
{
  return heldSlot().slot();
}

void releaseCurrentLogSlot()
{
  heldSlot() = LogSlot();
  heldLogs().clear();
}

std::filesystem::path spawnedServerLogFile(const std::string_view serverAppName)
{
  return spawnedServerLogFile(serverAppName, currentLogSlot());
}

std::filesystem::path spawnedServerLogFile(const std::string_view serverAppName, const int slot)
{
  return defaultLogFile(logSlotName(serverAppName, slot));
}

std::string spawnedServerLogFileArgument(const std::string_view serverAppName)
{
  return logFileArgumentForPath(absoluteOrSelf(spawnedServerLogFile(serverAppName)));
}

std::shared_ptr<FileSink> addFileSinkFromArguments(const int argc, char** argv,
                                                   const std::string_view appName,
                                                   const LogCategory category)
{
  try
  {
    return addFileSinkFromArguments(argc, argv, appName, category, defaultLogFile(appName).parent_path());
  }
  catch (...)
  {
    return nullptr;
  }
}

std::shared_ptr<FileSink> addFileSinkFromArguments(const int argc, char** argv,
                                                   const std::string_view appName,
                                                   const LogCategory category,
                                                   const std::filesystem::path& logDirectory)
{
  try
  {
    std::filesystem::path file;
    bool disabled = false;

    for (int i = 1; i < argc; ++i)
    {
      const std::string arg = argv[i];
      if (arg == "--no-log-file")
      {
        disabled = true;
      }
      // A trailing --log-file with nothing after it is treated as absent rather than as an empty path.
      else if (arg == "--log-file" && i + 1 < argc)
      {
        file = argv[++i];
      }
    }

    if (disabled)
    {
      return nullptr;
    }

    LogSlot slot;
    if (file.empty())
    {
      slot = acquireLogSlot(logDirectory, appName);
      file = slot.file();
    }

    auto sink = openSink(file, std::move(slot));

    if (!sink)
    {
      Log::warn(category, "Could not open log file " + file.string());
      return nullptr;
    }

    finishAtExit(sink);
    Log::addSink(sink);
    Log::info(category, "Logging to " + file.string());

    return sink;
  }
  catch (...)
  {
    return nullptr;
  }
}

std::string logFileArgument(const std::string_view appName)
{
  return logFileArgumentForPath(absoluteOrSelf(defaultLogFile(appName)));
}

std::string logFileArgumentForPath(const std::filesystem::path& file)
{
  const auto path = file.string();

  if (path.find('"') != std::string::npos)
  {
    return {};
  }

  return "--log-file \"" + path + "\"";
}
