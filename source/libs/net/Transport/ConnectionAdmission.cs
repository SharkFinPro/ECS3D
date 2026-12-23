namespace ECS3DNetTransport;

// Matches net::ConnectResult (ConnectResult.h). The server's answer to a handshake carries one of these, and
// ClientConnect returns one. ServerFull and TooManyFromAddress are reserved for connection caps.
internal enum ConnectResult : byte
{
  Failed = 0,
  Accepted = 1,
  Refused = 2,
  TimedOut = 3,
  ServerFull = 4,
  TooManyFromAddress = 5,
  WrongToken = 6,
  WrongVersion = 7,
  BadHandshake = 8,
}
