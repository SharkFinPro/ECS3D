#ifndef SCRIPTFAULTWIRE_H
#define SCRIPTFAULTWIRE_H

#include <Protocol.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <uuid.h>

// A script that stopped because it threw.
struct ScriptFault {
  // The object's uuid, or the scene's for a scene script.
  uuids::uuid owner;
  std::string className;
  // Empty, like message, for a connection that may not read exception text.
  std::string method;
  std::string message;

  [[nodiscard]] bool operator==(const ScriptFault&) const = default;
};

// MessageType::scriptFaults: every stopped script, as far as it fits.
struct ScriptFaultReport {
  // How many are stopped, which can be more than are listed.
  uint32_t total = 0;
  std::vector<ScriptFault> faults;
};

namespace replication {
  inline constexpr std::size_t maxScriptFaults = 64;
  inline constexpr std::size_t maxFaultClassNameBytes = 256;
  inline constexpr std::size_t maxFaultMethodBytes = 128;
  inline constexpr std::size_t maxFaultMessageBytes = 256;

  // The first line of text, cut to maxBytes without splitting a UTF-8 character.
  [[nodiscard]] std::string boundedFaultText(std::string_view text, std::size_t maxBytes);

  // Lists at most maxScriptFaults and cuts every string to its limit. withText false leaves out the method and
  // message.
  [[nodiscard]] net::Message buildScriptFaults(const std::vector<ScriptFault>& faults, bool withText);

  // The same for the first entries of a longer list, total long.
  [[nodiscard]] net::Message buildScriptFaults(const std::vector<ScriptFault>& faults, std::size_t total,
                                               bool withText);

  // Throws net::MessageError for too many entries, a total below the entry count, a nil uuid, an empty or over-long
  // string, or a payload of the wrong length.
  [[nodiscard]] ScriptFaultReport readScriptFaults(const net::Message& message);
}

#endif //SCRIPTFAULTWIRE_H
