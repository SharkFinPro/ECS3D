using System;
using System.Collections.Generic;
using System.Net;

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

// Whether a connection got a slot; the names of the reasons appear in the rejection log line.
internal enum SlotResult
{
  Claimed,
  ServerFull,
  TooManyFromAddress,
}

// Counts the connections holding a slot, in total and per address, from accept until their socket is closed.
internal sealed class ConnectionLimiter
{
  private readonly object _lock = new();
  private readonly Dictionary<IPAddress, int> _perAddress = new();
  private int _total;

  // Claimed when a slot was taken, else the reason there is none.
  public SlotResult TryClaim(IPAddress address, int maxTotal, int maxPerAddress)
  {
    lock (_lock)
    {
      if (_total >= maxTotal)
      {
        return SlotResult.ServerFull;
      }

      var held = _perAddress.GetValueOrDefault(address);
      if (held >= maxPerAddress)
      {
        return SlotResult.TooManyFromAddress;
      }

      _perAddress[address] = held + 1;
      ++_total;

      return SlotResult.Claimed;
    }
  }

  public void Release(IPAddress address)
  {
    lock (_lock)
    {
      var held = _perAddress.GetValueOrDefault(address);
      if (held == 0)
      {
        return;
      }

      if (held == 1)
      {
        _perAddress.Remove(address);
      }
      else
      {
        _perAddress[address] = held - 1;
      }

      --_total;
    }
  }
}

// A warning any peer can provoke: at most maxPerWindow lines per window, then a count of the rest.
internal sealed class RateLimitedLog(int maxPerWindow, int windowMs, Func<long> milliseconds)
{
  private readonly object _lock = new();
  private long _windowStart;
  private int _logged;
  private int _suppressed;

  public void Warn(string message)
  {
    Flush();

    lock (_lock)
    {
      if (_logged >= maxPerWindow)
      {
        ++_suppressed;
        return;
      }

      ++_logged;
    }

    Transport.Log(TransportLogLevel.Warn, message);
  }

  // Starts a new window once the current one has passed, reporting what it left out.
  public void Flush()
  {
    int suppressed;
    lock (_lock)
    {
      var now = milliseconds();
      if (now - _windowStart < windowMs)
      {
        return;
      }

      suppressed = _suppressed;
      _windowStart = now;
      _logged = 0;
      _suppressed = 0;
    }

    if (suppressed > 0)
    {
      Transport.Log(TransportLogLevel.Warn, $"Rejected {suppressed} more connections without logging each one.");
    }
  }
}
