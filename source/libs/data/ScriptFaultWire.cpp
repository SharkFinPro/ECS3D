#include "ScriptFaultWire.h"
#include "WireTypes.h"
#include <algorithm>

namespace {
  // A uuid and three empty strings.
  constexpr std::size_t minFaultBytes = sizeof(uuids::uuid) + 3 * sizeof(uint32_t);

  std::string readBounded(net::MessageReader& reader, const std::size_t maxBytes)
  {
    auto text = reader.readString();

    if (text.size() > maxBytes)
    {
      throw net::MessageError("Refused an over-long string in a script fault list");
    }

    return text;
  }

  ScriptFault readFault(net::MessageReader& reader)
  {
    ScriptFault fault;
    fault.owner = reader.read<uuids::uuid>();
    fault.className = readBounded(reader, replication::maxFaultClassNameBytes);

    if (fault.owner.is_nil() || fault.className.empty())
    {
      throw net::MessageError("Refused a script fault without an owner or a class name");
    }

    fault.method = readBounded(reader, replication::maxFaultMethodBytes);
    fault.message = readBounded(reader, replication::maxFaultMessageBytes);

    return fault;
  }
}

namespace replication {
  std::string boundedFaultText(const std::string_view text, const std::size_t maxBytes)
  {
    auto line = text.substr(0, text.find_first_of("\r\n"));

    if (line.size() > maxBytes)
    {
      std::size_t end = maxBytes;
      // A byte of the form 10xxxxxx continues the character before it.
      while (end > 0 && (static_cast<unsigned char>(line[end]) & 0xC0) == 0x80)
      {
        --end;
      }

      line = line.substr(0, end);
    }

    return std::string(line);
  }

  net::Message buildScriptFaults(const std::vector<ScriptFault>& faults, const bool withText)
  {
    return buildScriptFaults(faults, faults.size(), withText);
  }

  net::Message buildScriptFaults(const std::vector<ScriptFault>& faults, const std::size_t total, const bool withText)
  {
    const auto count = std::min(faults.size(), maxScriptFaults);

    net::Message message(net::MessageType::scriptFaults);
    message.write(static_cast<uint32_t>(total));
    message.write(static_cast<uint32_t>(count));

    for (std::size_t i = 0; i < count; ++i)
    {
      const auto& fault = faults[i];
      message.write(fault.owner);
      message.writeString(boundedFaultText(fault.className, maxFaultClassNameBytes));
      message.writeString(withText ? boundedFaultText(fault.method, maxFaultMethodBytes) : std::string());
      message.writeString(withText ? boundedFaultText(fault.message, maxFaultMessageBytes) : std::string());
    }

    return message;
  }

  ScriptFaultReport readScriptFaults(const net::Message& message)
  {
    net::MessageReader reader(message);

    ScriptFaultReport report;
    report.total = reader.read<uint32_t>();
    const auto count = reader.read<uint32_t>();

    if (count > maxScriptFaults || count > report.total || count > reader.remaining() / minFaultBytes)
    {
      throw net::MessageError("Refused a script fault list with a bad count");
    }

    report.faults.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
      report.faults.push_back(readFault(reader));
    }

    if (reader.remaining() != 0)
    {
      throw net::MessageError("Refused a script fault list with trailing bytes");
    }

    return report;
  }
}
