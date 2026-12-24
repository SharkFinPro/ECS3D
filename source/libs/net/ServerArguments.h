#ifndef SERVERARGUMENTS_H
#define SERVERARGUMENTS_H

#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace net {

// The --port flag (with its leading space) for a spawned local server, so the server listens on the port its
// parent connects to.
[[nodiscard]] inline std::string serverPortArgument(const int port)
{
  return " --port " + std::to_string(port);
}

// The --bind flag for a spawned local server, so only this machine can reach it.
[[nodiscard]] inline std::string spawnedServerBindArgument()
{
  return " --bind 127.0.0.1";
}

// A whole string of decimal digits naming a number from minimum to maximum. Anything else - empty, signed,
// padded, trailing characters, out of range - is nullopt.
[[nodiscard]] inline std::optional<int> parseBoundedNumber(const std::string_view text, const int minimum,
                                                           const int maximum)
{
  if (text.empty() || text.front() < '0' || text.front() > '9')
  {
    return std::nullopt;
  }

  int value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size() || value < minimum || value > maximum)
  {
    return std::nullopt;
  }

  return value;
}

// The value of a --port flag: a whole string of decimal digits naming a port from 0 to 65535 (0 lets the OS
// pick). Anything else - empty, signed, padded, trailing characters, out of range - is nullopt.
[[nodiscard]] inline std::optional<int> parsePortArgument(const std::string_view text)
{
  return parseBoundedNumber(text, 0, 65535);
}

// The value of a --port-file flag: any non-empty path.
[[nodiscard]] inline std::optional<std::string> parsePortFileArgument(const std::string_view text)
{
  if (text.empty())
  {
    return std::nullopt;
  }

  return std::string(text);
}

// The value of a --bind flag: any non-empty text. The transport decides whether it is an address.
[[nodiscard]] inline std::optional<std::string> parseBindArgument(const std::string_view text)
{
  if (text.empty())
  {
    return std::nullopt;
  }

  return std::string(text);
}

// The value of a --stats-interval flag: a whole string of decimal digits naming seconds from 0 to 3600 (0 turns the
// summary off). Anything else is nullopt.
[[nodiscard]] inline std::optional<int> parseStatsIntervalArgument(const std::string_view text)
{
  return parseBoundedNumber(text, 0, 3600);
}

// The value of a --player-max-message flag, in KiB: 1 up to the 64 MiB no message may exceed.
[[nodiscard]] inline std::optional<int> parsePlayerMaxMessageArgument(const std::string_view text)
{
  return parseBoundedNumber(text, 1, 64 * 1024);
}

// The value of a --player-rate flag, in KiB per second: 0 (unlimited) to 1 GiB per second.
[[nodiscard]] inline std::optional<int> parsePlayerRateArgument(const std::string_view text)
{
  return parseBoundedNumber(text, 0, 1024 * 1024);
}

// The value of a --player-queue flag, in KiB: 1 to the 512 MiB an editor is allowed.
[[nodiscard]] inline std::optional<int> parsePlayerQueueArgument(const std::string_view text)
{
  return parseBoundedNumber(text, 1, 512 * 1024);
}

// The --debug-scripts flag (with its leading space) for a spawned local server; empty when off.
[[nodiscard]] inline std::string debugScriptsArgument(const bool debug)
{
  return debug ? " --debug-scripts" : "";
}

}

#endif //SERVERARGUMENTS_H
