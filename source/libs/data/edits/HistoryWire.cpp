#include "HistoryWire.h"
#include <stdexcept>

namespace edits {

namespace {
  bool isHistoryStepInner(const net::MessageType type)
  {
    switch (type)
    {
      case net::MessageType::editComponent:
      case net::MessageType::sceneEdit:
      case net::MessageType::addAsset:
      case net::MessageType::renameAsset:
      case net::MessageType::removeAsset:
      case net::MessageType::setModelSkeleton:
      case net::MessageType::terrainEdit:
        return true;
      default:
        return false;
    }
  }
}

void EditVerdict::reset()
{
  m_applied = false;
  m_refusal.reset();
}

void EditVerdict::noteApplied()
{
  m_applied = true;
}

void EditVerdict::refuse(const std::string_view reason)
{
  m_refusal = std::string(reason);
}

void EditVerdict::noteThrow()
{
  if (!m_applied && !m_refusal)
  {
    refuse("the server could not apply it");
  }
}

const std::optional<std::string>& EditVerdict::refusal() const
{
  return m_refusal;
}

net::Message packHistoryStep(const std::uint64_t entryId, const net::Message& inner)
{
  net::Message message(net::MessageType::historyStep);
  message.reserve(sizeof(entryId) + sizeof(net::MessageType) + inner.size());
  message.write(entryId);
  message.write(inner.getType());
  message.appendBytes(inner.bytes());
  return message;
}

std::optional<HistoryStep> unpackHistoryStep(const net::Message& message)
{
  if (message.getType() != net::MessageType::historyStep
      || message.size() < sizeof(std::uint64_t) + sizeof(net::MessageType))
  {
    return std::nullopt;
  }

  net::MessageReader reader(message);
  const auto entryId = reader.read<std::uint64_t>();
  const auto type = reader.read<net::MessageType>();

  if (!isHistoryStepInner(type))
  {
    return std::nullopt;
  }

  return HistoryStep{ entryId, net::Message(type, reader.readBytes(reader.remaining())) };
}

net::Message packHistoryRefusal(const std::uint64_t entryId, const std::string_view reason)
{
  net::Message message(net::MessageType::historyRefused);
  message.write(entryId);
  message.writeString(reason.substr(0, maxHistoryRefusalReason));
  return message;
}

std::optional<HistoryRefusal> unpackHistoryRefusal(const net::Message& message)
{
  if (message.getType() != net::MessageType::historyRefused)
  {
    return std::nullopt;
  }

  try
  {
    net::MessageReader reader(message);
    HistoryRefusal refusal;
    refusal.entryId = reader.read<std::uint64_t>();
    refusal.reason = reader.readString();

    if (reader.remaining() != 0 || refusal.reason.size() > maxHistoryRefusalReason)
    {
      return std::nullopt;
    }

    return refusal;
  }
  catch (const std::runtime_error&)
  {
    return std::nullopt;
  }
}

}
