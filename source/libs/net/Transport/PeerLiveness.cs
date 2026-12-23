using System;
using System.Threading;

namespace ECS3DNetTransport;

// When a connection was last heard from, and whether a ping has been waiting on it since.
internal sealed class PeerLiveness
{
  private long _lastHeard = Environment.TickCount64;
  private long _pingSentAt;

  public void Heard()
  {
    Volatile.Write(ref _lastHeard, Environment.TickCount64);
    Volatile.Write(ref _pingSentAt, 0);
  }

  // Called once a ping has been written to the socket; keeps the time of the oldest unanswered one.
  public void PingWritten()
  {
    Interlocked.CompareExchange(ref _pingSentAt, Environment.TickCount64, 0);
  }

  // A ping queued behind a large message has not been written yet, so a peer still receiving that message is
  // not judged silent; replyWindowMs then gives it time to drain the socket buffers and answer.
  public bool IsSilent(int timeoutMs, int replyWindowMs)
  {
    var pingSentAt = Volatile.Read(ref _pingSentAt);
    var now = Environment.TickCount64;

    return timeoutMs > 0 && pingSentAt != 0 && now - pingSentAt >= replyWindowMs &&
           now - Volatile.Read(ref _lastHeard) >= timeoutMs;
  }
}

// The server's ping timer thread.
internal sealed class Heartbeat
{
  private ManualResetEventSlim? _stop;
  private Thread? _thread;

  public void Start(int intervalMs, Action tick)
  {
    var stop = new ManualResetEventSlim();
    _stop = stop;
    _thread = new Thread(() =>
    {
      while (!stop.Wait(intervalMs))
      {
        try
        {
          tick();
        }
        catch (Exception e)
        {
          Transport.Log(TransportLogLevel.Error, $"The ping tick failed: {e.Message}");
        }
      }
    }) { IsBackground = true, Name = "ecs3d-net-ping" };
    _thread.Start();
  }

  public void Stop()
  {
    _stop?.Set();
    TransportBackend.JoinThread(_thread, "ping");
    _thread = null;
    _stop = null;
  }
}
