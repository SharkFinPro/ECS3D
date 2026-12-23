#include "LogSetup.h"
#include "Log.h"
#include "LogSlot.h"
#include "UserDataDirectory.h"
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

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

    auto sink = std::make_shared<FileSink>(file);

    if (!sink->isOpen())
    {
      Log::warn(category, "Could not open log file " + file.string());
      return nullptr;
    }

    if (slot.holdsLock())
    {
      heldSlot() = std::move(slot);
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
