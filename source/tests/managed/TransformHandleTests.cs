using System;
using System.Collections.Generic;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Transform against a fake table that allocates nothing and can replace or remove the object behind a handle.
// Object "n" is read as (handle, 0, 0), so a result shows which handle reached the native side.
[Collection("BridgeInstances")]
public sealed unsafe class TransformHandleTests : IDisposable
{
  // The handle each object resolves to; 0 while it is gone.
  private static readonly ulong[] Current = new ulong[4];
  private static readonly Vector3[] Written = new Vector3[4];
  private static readonly List<string> Warnings = new();
  private static readonly List<ulong[]> WorldBatches = new();
  private static int s_acquires;

  private readonly TransformBindings _transform = NativeBindings.Transform;
  private readonly LogBindings _log = NativeBindings.Log;
  private readonly Func<long> _clock = LostTransformWarning.Clock;
  private long _now;

  public TransformHandleTests()
  {
    ResetFake();
    LostTransformWarning.Clock = () => _now;
    NativeBindings.Log = new LogBindings { write = &WriteLog };
    NativeBindings.Transform = new TransformBindings
    {
      getPosition = &GetPosition,
      setPosition = &SetPosition,
      acquireHandle = &Acquire,
      getPositions = &GetPositions,
      setPositions = &SetPositions,
      setWorldPositions = &SetWorldPositions
    };
  }

  public void Dispose()
  {
    NativeBindings.Transform = _transform;
    NativeBindings.Log = _log;
    LostTransformWarning.Clock = _clock;
    LostTransformWarning.reset();
  }

  private static void ResetFake()
  {
    for (var i = 0; i < Current.Length; i++)
    {
      Current[i] = (ulong)(10 + i);
      Written[i] = Vector3.Zero;
    }

    Warnings.Clear();
    WorldBatches.Clear();
    s_acquires = 0;
    LostTransformWarning.reset();
  }

  private static Transform[] Wrappers() => new[] { new Transform("0"), new Transform("1"), new Transform("2") };

  [Fact]
  public void AcquiresAgainWhenTheObjectIsReplaced()
  {
    var transform = new Transform("1");
    Assert.Equal(11f, transform.getPosition().X);

    Current[1] = 21;
    Assert.Equal(21f, transform.getPosition().X);

    Current[1] = 31;
    transform.setLocalPosition(4f, 5f, 6f);
    Assert.Equal(31f, transform.getPosition().X);

    Assert.Equal(new Vector3(4f, 5f, 6f), Written[1]);
    Assert.Equal(3, s_acquires);
    Assert.Empty(Warnings);
  }

  [Fact]
  public void AGoneObjectIsANoOpUntilItIsBackAndWarnsOncePerLoss()
  {
    var transform = new Transform("1");
    transform.setLocalPosition(1f, 1f, 1f);

    Current[1] = 0;
    Assert.Equal(Vector3.Zero, transform.getPosition());
    transform.setLocalPosition(2f, 2f, 2f);
    Assert.Equal(Vector3.One, Written[1]);
    Assert.Contains("'1'", Assert.Single(Warnings));

    Current[1] = 21;
    Assert.Equal(21f, transform.getPosition().X);

    _now += 5000;
    Current[1] = 0;
    transform.getPosition();
    transform.getPosition();
    Assert.Equal(2, Warnings.Count);
    // One lookup for each of the four calls that had no object, plus the two that found it.
    Assert.Equal(6, s_acquires);
  }

  [Fact]
  public void LostWrappersShareOneWarningAWindowThatCountsTheRest()
  {
    Array.Fill(Current, 0ul);
    new Transform("0").getPosition();
    new Transform("1").getPosition();
    _now += 4999;
    new Transform("2").getPosition();
    Assert.DoesNotContain("more were lost", Assert.Single(Warnings));

    _now += 1;
    new Transform("3").getPosition();

    Assert.Equal(2, Warnings.Count);
    Assert.Contains("'3'", Warnings[1]);
    Assert.Contains("2 more were lost", Warnings[1]);
  }

  [Fact]
  public void AReloadForgetsTheWarningWindow()
  {
    Current[0] = 0;
    new Transform("0").getPosition();
    new Transform("0").getPosition();

    Bridge.ResetForTests();
    new Transform("0").getPosition();

    Assert.Equal(2, Warnings.Count);
    Assert.DoesNotContain("more were lost", Warnings[1]);
  }

  [Fact]
  public void BatchReadsAlignWithTheWrappersAndRetryStaleOnes()
  {
    var transforms = new[] { new Transform("0"), new Transform("1"), null!, new Transform("2") };
    var positions = new Vector3[4];
    Assert.Equal(3, World.getPositions(transforms, positions));

    Current[0] = 0;
    Current[1] = 21;
    Assert.Equal(2, World.getPositions(transforms, positions));

    Assert.Equal(new[] { 0f, 21f, 0f, 12f }, Array.ConvertAll(positions, p => p.X));
    Assert.Single(Warnings);
  }

  [Fact]
  public void BatchWritesReachEveryLiveWrapper()
  {
    var transforms = Wrappers();
    var positions = new[] { Vector3.UnitX, Vector3.UnitY, Vector3.UnitZ };
    Assert.Equal(3, World.setLocalPositions(transforms, positions));

    Current[1] = 21;
    Current[2] = 0;
    Array.Fill(Written, Vector3.Zero);

    Assert.Equal(2, World.setLocalPositions(transforms, positions));
    Assert.Equal(new[] { Vector3.UnitX, Vector3.UnitY, Vector3.Zero, Vector3.Zero }, Written);
  }

  [Fact]
  public void AWorldBatchWithAStaleHandleRunsAgainWhole()
  {
    var transforms = Wrappers();
    var positions = new[] { Vector3.UnitX, Vector3.UnitY, Vector3.UnitZ };
    Assert.Equal(3, World.setWorldPositions(transforms, positions));
    Assert.Single(WorldBatches);

    Current[0] = 20;
    WorldBatches.Clear();
    Array.Fill(Written, Vector3.Zero);

    Assert.Equal(3, World.setWorldPositions(transforms, positions));
    // The second run has every handle, so the first entry is set before the ones after it again.
    Assert.Equal(new[] { 20ul, 11ul, 12ul }, WorldBatches[^1]);
    Assert.Equal(2, WorldBatches.Count);
    Assert.Equal(new[] { Vector3.UnitX, Vector3.UnitY, Vector3.UnitZ, Vector3.Zero }, Written);
  }

  [Fact]
  public void BatchRejectsASpanShorterThanTheTransforms()
  {
    var transforms = Wrappers();

    Assert.Throws<ArgumentException>(() => World.getPositions(transforms, new Vector3[2]));
    Assert.Throws<ArgumentException>(() => World.setLocalPositions(transforms, new Vector3[2]));
    Assert.Throws<ArgumentException>(() => World.setWorldPositions(transforms, new Vector3[2]));
  }

  [Theory]
  [InlineData(3)]
  [InlineData(1000)]
  public void ReadingAndWritingPositionsAllocatesNothing(int batch)
  {
    var transforms = new Transform[batch];
    var wrappers = Wrappers();
    for (var i = 0; i < batch; i++)
    {
      transforms[i] = wrappers[i % wrappers.Length];
    }

    var positions = new Vector3[batch];
    void Tick()
    {
      for (var i = 0; i < 1000; i++)
      {
        wrappers[0].setLocalPosition(wrappers[0].getPosition());
      }

      World.getPositions(transforms, positions);
      World.setLocalPositions(transforms, positions);
    }

    // The first pass acquires the handles and fills the array pool.
    Tick();
    var before = GC.GetAllocatedBytesForCurrentThread();
    Tick();

    Assert.Equal(0, GC.GetAllocatedBytesForCurrentThread() - before);
    Assert.Equal(12f, positions[2].X);
  }

  private static int IndexOf(ulong handle) => handle == 0 ? -1 : Array.IndexOf(Current, handle);

  [UnmanagedCallersOnly]
  private static ulong Acquire(IntPtr uuid)
  {
    s_acquires++;
    return Current[Marshal.ReadByte(uuid) - '0'];
  }

  [UnmanagedCallersOnly]
  private static TransformAccess GetPosition(ulong handle, Vector3* value)
  {
    if (IndexOf(handle) < 0)
    {
      return TransformAccess.Stale;
    }

    *value = new Vector3(handle, 0f, 0f);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess SetPosition(ulong handle, float x, float y, float z)
  {
    var index = IndexOf(handle);
    if (index < 0)
    {
      return TransformAccess.Stale;
    }

    Written[index] = new Vector3(x, y, z);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static int GetPositions(ulong* handles, int count, Vector3* positions)
  {
    var reached = 0;
    for (var i = 0; i < count; i++)
    {
      var found = IndexOf(handles[i]) >= 0;
      positions[i] = found ? new Vector3(handles[i], 0f, 0f) : Vector3.Zero;
      handles[i] = found ? handles[i] : 0;
      reached += found ? 1 : 0;
    }

    return reached;
  }

  [UnmanagedCallersOnly]
  private static int SetPositions(ulong* handles, int count, Vector3* positions)
  {
    var reached = 0;
    for (var i = 0; i < count; i++)
    {
      var index = IndexOf(handles[i]);
      if (index < 0)
      {
        handles[i] = 0;
        continue;
      }

      Written[index] = positions[i];
      reached++;
    }

    return reached;
  }

  [UnmanagedCallersOnly]
  private static int SetWorldPositions(ulong* handles, int count, Vector3* positions)
  {
    WorldBatches.Add(new ReadOnlySpan<ulong>(handles, count).ToArray());

    var reached = 0;
    for (var i = 0; i < count; i++)
    {
      var index = IndexOf(handles[i]);
      if (index < 0)
      {
        handles[i] = 0;
        continue;
      }

      Written[index] = positions[i];
      reached++;
    }

    return reached;
  }

  [UnmanagedCallersOnly]
  private static void WriteLog(int level, IntPtr message)
  {
    if (level == 3)
    {
      Warnings.Add(Marshal.PtrToStringUTF8(message) ?? "");
    }
  }
}
