#ifndef CONNECTRESULT_H
#define CONNECTRESULT_H

#include <cstdint>

namespace net {

// Matches ECS3DNetTransport.ConnectResult (ConnectionAdmission.cs): how a connect attempt ended. serverFull and
// tooManyFromAddress are reserved for connection caps.
enum class ConnectResult : uint8_t
{
  failed = 0,
  accepted = 1,
  refused = 2,
  timedOut = 3,
  serverFull = 4,
  tooManyFromAddress = 5,
  wrongToken = 6,
  wrongVersion = 7,
  badHandshake = 8,
};

// A short reason to show the user.
[[nodiscard]] constexpr const char* describe(const ConnectResult result) noexcept
{
  switch (result)
  {
    case ConnectResult::accepted:
      return "connected";
    case ConnectResult::refused:
      return "nothing is listening at that address";
    case ConnectResult::timedOut:
      return "the server did not answer in time";
    case ConnectResult::serverFull:
      return "the server is full";
    case ConnectResult::tooManyFromAddress:
      return "the server has too many connections from this address";
    case ConnectResult::wrongToken:
      return "the server rejected the edit token";
    case ConnectResult::wrongVersion:
      return "the server runs a different version of the engine";
    case ConnectResult::badHandshake:
      return "the server did not understand the handshake";
    case ConnectResult::failed:
      break;
  }

  return "the connection failed";
}

// Extra advice for an attempt that got no answer: a server without this handshake never sends one.
[[nodiscard]] constexpr const char* versionHint(const ConnectResult result) noexcept
{
  if (result == ConnectResult::timedOut || result == ConnectResult::failed)
  {
    return " The server may be a different version of the engine.";
  }

  return "";
}

// Whether the server answered in a way that trying again will not change.
[[nodiscard]] constexpr bool endsConnectRetries(const ConnectResult result) noexcept
{
  return result == ConnectResult::serverFull || result == ConnectResult::tooManyFromAddress
         || result == ConnectResult::wrongToken || result == ConnectResult::wrongVersion;
}

}

#endif //CONNECTRESULT_H
