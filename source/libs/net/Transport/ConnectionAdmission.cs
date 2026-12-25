using System;
using System.Collections.Generic;
using System.Net;
using System.Net.Sockets;
using System.Threading;

namespace ECS3DNetTransport;

// Matches net::ConnectResult (ConnectResult.h). The server's answer to a handshake carries one of these, and
// ClientConnect returns one.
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

// Counts the connections holding a slot, in total and per address, from accept until their socket is closed.
internal sealed class ConnectionLimiter
{
  private readonly object _lock = new();
  private readonly Dictionary<IPAddress, int> _perAddress = new();
  private int _total;

  // Accepted when a slot was claimed, else the reason there is none.
  public ConnectResult TryClaim(IPAddress address, int maxTotal, int maxPerAddress)
  {
    lock (_lock)
    {
      if (_total >= maxTotal)
      {
        return ConnectResult.ServerFull;
      }

      var held = _perAddress.GetValueOrDefault(address);
      if (held >= maxPerAddress)
      {
        return ConnectResult.TooManyFromAddress;
      }

      _perAddress[address] = held + 1;
      ++_total;

      return ConnectResult.Accepted;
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

// Short-lived threads that tell an over-cap peer why it is refused. Only maxRunning run at once; a socket
// past that is closed unanswered, so a flood cannot pile up threads.
internal sealed class Refusals(int maxRunning)
{
  private readonly object _lock = new();
  private readonly Dictionary<Thread, TcpClient> _running = new();
  private bool _closed;

  public void Open()
  {
    lock (_lock)
    {
      _closed = false;
    }
  }

  public void Run(TcpClient client, Action<TcpClient> answer)
  {
    lock (_lock)
    {
      if (!_closed && _running.Count < maxRunning)
      {
        var thread = new Thread(() => Answer(client, answer)) { IsBackground = true, Name = "ecs3d-net-refuse" };
        _running.Add(thread, client);
        thread.Start();

        return;
      }
    }

    try { client.Close(); } catch { /* ignore */ }
  }

  private void Answer(TcpClient client, Action<TcpClient> answer)
  {
    try
    {
      answer(client);
    }
    catch
    {
      // Best effort: a peer that cannot be told is closed all the same.
    }

    try { client.Close(); } catch { /* ignore */ }

    lock (_lock)
    {
      _running.Remove(Thread.CurrentThread);
    }
  }

  public void Stop()
  {
    Thread[] threads;
    lock (_lock)
    {
      _closed = true;
      foreach (var client in _running.Values)
      {
        try { client.Close(); } catch { /* ignore */ }
      }

      threads = [.. _running.Keys];
    }

    foreach (var thread in threads)
    {
      TransportBackend.JoinThread(thread, "refusal");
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
