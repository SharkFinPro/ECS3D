#ifndef PORTFILE_H
#define PORTFILE_H

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace net {

// A spawned local server started with --port 0 reports the port it bound through a small file its parent names
// with --port-file, so the parent connects to its own child rather than to whatever holds a fixed port.

// A path no other launch shares, under the system temp directory.
[[nodiscard]] std::filesystem::path uniquePortFilePath();

// The --port 0 and --port-file flags (with a leading space) for a spawned server. Empty when the path cannot be
// quoted on a command line or is not plain ASCII (the command line is narrowed through the ANSI code page on
// Windows), so the caller can tell the flags were not produced.
[[nodiscard]] std::string serverPortFileArguments(const std::filesystem::path& file);

// Deletes the port file and its temporary sibling, if they exist.
void removePortFile(const std::filesystem::path& file);

// Writes the port to a temporary sibling and renames it over the file, so a reader never sees a partial value.
[[nodiscard]] bool writePortFile(const std::filesystem::path& file, int port);

// The port the file holds: decimal digits naming 1-65535, optionally followed by whitespace. A missing, empty or
// malformed file is nullopt.
[[nodiscard]] std::optional<int> readPortFile(const std::filesystem::path& file);

enum class PortFileWait {
  found,
  childExited,
  timedOut,
  stopped
};

struct PortFileResult {
  PortFileWait status = PortFileWait::timedOut;
  int port = 0;
};

// Polls for a valid port file until it appears, `childExited` reports true, or the timeout passes. The file is
// checked once more after the child is seen to have exited, since a server can write it and then stop.
// `pause`, when given, replaces the sleep between polls and returns true to stop the wait.
[[nodiscard]] PortFileResult waitForPortFile(const std::filesystem::path& file, std::chrono::milliseconds timeout,
                                             const std::function<bool()>& childExited,
                                             std::chrono::milliseconds pollInterval = std::chrono::milliseconds(50),
                                             const std::function<bool(std::chrono::milliseconds)>& pause = {});

}

#endif //PORTFILE_H
