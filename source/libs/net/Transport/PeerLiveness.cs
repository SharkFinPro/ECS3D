using System;
using System.Threading;

namespace ECS3DNetTransport;

// When a server last heard anything from a connection.
internal sealed class PeerLiveness
{
  private long _lastHeard = Environment.TickCount64;

  public void Heard()
  {
    Volatile.Write(ref _lastHeard, Environment.TickCount64);
  }

  public bool IsSilent(int timeoutMs)
  {
    return Environment.TickCount64 - Volatile.Read(ref _lastHeard) >= timeoutMs;
  }
}

// Notices that the silence check itself stopped running, as after the machine slept, when the silence it would
// find is not the peers' doing. Times are Environment.TickCount64 values.
internal sealed class SilenceClock(int intervalMs, long now)
{
  private long _lastTick = now;

  public bool Stalled(long tick)
  {
    var gap = tick - _lastTick;
    _lastTick = tick;

    return gap > Math.Max(5L * intervalMs, 2000);
  }
}

// Runs tick every intervalMs on its own thread until stopped. Stop it once.
internal sealed class PeriodicThread
{
  private readonly ManualResetEventSlim _stop = new();

  public Thread Thread { get; }

  public PeriodicThread(int intervalMs, string name, Action tick)
  {
    Thread = new Thread(() => Run(intervalMs, tick)) { IsBackground = true, Name = name };
    Thread.Start();
  }

  private void Run(int intervalMs, Action tick)
  {
    while (!_stop.Wait(intervalMs))
    {
      try
      {
        tick();
      }
      catch (Exception e)
      {
        Transport.Log(TransportLogLevel.Error, $"A tick of the {Thread.Name} thread failed: {e.Message}");
      }
    }
  }

  public void Stop()
  {
    _stop.Set();
    TransportBackend.JoinThread(Thread, Thread.Name ?? "periodic");

    // A thread that outlived the bounded join still waits on the event.
    if (!Thread.IsAlive)
    {
      _stop.Dispose();
    }
  }
}
