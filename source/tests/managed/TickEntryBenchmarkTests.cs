using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;
using Xunit.Abstractions;

namespace ECS3DManagedTests;

[Collection("BridgeInstances")]
public sealed unsafe class TickEntryBenchmarkTests : IDisposable
{
  private sealed class Idle : ScriptBase
  {
  }

  private const int Scripts = 1000;
  private const int Ticks = 500;

  private readonly ITestOutputHelper _output;

  public TickEntryBenchmarkTests(ITestOutputHelper output)
  {
    _output = output;
    Bridge.ResetForTests();
  }

  public void Dispose() => Bridge.ResetForTests();

  // start takes the uuid and class name strings and calls an empty virtual, the shape a per-tick call has
  // when it is addressed by name. Remove the Skip to measure what an idle script avoids.
  [Fact(Skip = "benchmark, run by hand")]
  public void TimesAThousandEntriesByNameAndByHandle()
  {
    var uuids = new IntPtr[Scripts];
    var handles = new int[Scripts];
    var className = Marshal.StringToCoTaskMemUTF8(nameof(Idle));
    for (var i = 0; i < Scripts; i++)
    {
      var uuid = Guid.NewGuid().ToString();
      Bridge.AddInstance(uuid, nameof(Idle), new Idle());
      uuids[i] = Marshal.StringToCoTaskMemUTF8(uuid);
      handles[i] = TickHandles.Of(Bridge.Key(uuid, nameof(Idle)));
    }

    delegate* unmanaged<IntPtr, IntPtr, void> byName = &Bridge.start;
    delegate* unmanaged<int, void> byHandle = &Bridge.variableUpdate;

    var clock = Stopwatch.StartNew();
    for (var tick = 0; tick < Ticks; tick++)
    {
      foreach (var uuid in uuids)
      {
        byName(uuid, className);
      }
    }

    _output.WriteLine($"by name: {clock.Elapsed.TotalMilliseconds / Ticks} ms per {Scripts} calls");

    clock.Restart();
    for (var tick = 0; tick < Ticks; tick++)
    {
      foreach (var handle in handles)
      {
        byHandle(handle);
      }
    }

    _output.WriteLine($"by handle: {clock.Elapsed.TotalMilliseconds / Ticks} ms per {Scripts} calls");

    foreach (var uuid in uuids)
    {
      Marshal.FreeCoTaskMem(uuid);
    }

    Marshal.FreeCoTaskMem(className);
  }
}
