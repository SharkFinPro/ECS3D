#ifndef LOGSETUP_H
#define LOGSETUP_H

#include "FileSink.h"
#include "LogEntry.h"
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

// Every app registers the same file sink the same way, and the GUI-subsystem builds have no console to
// fall back on, so the argument handling lives here rather than three times over in main().
//
// Honors --log-file <path> (write there instead of the default) and --no-log-file (register nothing and
// return null). Without --log-file the file is the app's default log in the lowest free log slot (see
// LogSlot.h), and the slot stays held until the process exits. Never throws: a file that cannot be opened
// is a warning through Log and a null return, not a failure to start. The returned sink is the one
// registered, for a caller that wants to remove it again; the apps ignore it.
std::shared_ptr<FileSink> addFileSinkFromArguments(int argc, char** argv, std::string_view appName,
                                                   LogCategory category);

// The same, with the directory the default log slots live in named by the caller (the overload above uses
// the per-user logs directory), so a test can run the default path against a temporary directory.
std::shared_ptr<FileSink> addFileSinkFromArguments(int argc, char** argv, std::string_view appName,
                                                   LogCategory category,
                                                   const std::filesystem::path& logDirectory);

// Gives up the slot and the log locks this process holds, so the next default log opens in the lowest free
// one. For tests.
void releaseCurrentLogSlot();

// The slot this process took for its default log file, 1 when none was taken.
[[nodiscard]] int currentLogSlot();

// The log file of a server this process spawns: serverAppName ("editor-server") in slot 1, and
// "editor-server-k" in slot k, so concurrent parents never share a child's file.
[[nodiscard]] std::filesystem::path spawnedServerLogFile(std::string_view serverAppName);

// The same for an explicit slot.
[[nodiscard]] std::filesystem::path spawnedServerLogFile(std::string_view serverAppName, int slot);

// A --log-file flag for a child process's command line, naming an absolute path so it resolves against
// this process's working directory rather than the child's. The path is double quoted, since the user
// data directory contains a space on macOS and the command line is one string the launcher splits.
// There is no escape for a quote inside the path, so a path containing one yields an empty string: no
// flag, and the child falls back to its own default rather than being handed a truncated path.
[[nodiscard]] std::string logFileArgument(std::string_view appName);

// The same for a spawned server: spawnedServerLogFile(serverAppName) as the flag's path.
[[nodiscard]] std::string spawnedServerLogFileArgument(std::string_view serverAppName);

// The quoting rule of logFileArgument for an explicit path, so it can be tested without depending on where
// the user data directory happens to be.
[[nodiscard]] std::string logFileArgumentForPath(const std::filesystem::path& file);

#endif  // LOGSETUP_H
