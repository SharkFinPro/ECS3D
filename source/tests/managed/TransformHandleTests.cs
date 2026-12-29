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
  private static int s_acquires;
  private static long s_now;

  private readonly TransformBindings _transform = NativeBindings.Transform;
  private readonly LogBindings _log = NativeBindings.Log;
  private readonly Func<long> _clock = LostTransformWarning.Clock;

  public TransformHandleTests()
  {
    ResetFake();
    NativeBindings.Log = new LogBindings { write = &WriteLog };
    NativeBindings.Transform = new TransformBindings
    {
      getPosition = &GetPosition,
      setPosition = &SetPosition,
      acquireHandle = &Acquire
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
    s_acquires = 0;
    s_now = 0;
    LostTransformWarning.Clock = () => s_now;
    LostTransformWarning.reset();
  }

  [Fact]
  public void AcquiresAgainWhenTheObjectIsReplaced()
  {
    var transform = new Transform("1");
    Assert.Equal(11f, transform.getPosition().X);

    Current[1] = 21;
    Assert.Equal(21f, transform.getPosition().X);

    Current[1] = 31;
    transform.setPosition(4f, 5f, 6f);
    Assert.Equal(31f, transform.getPosition().X);

    Assert.Equal(new Vector3(4f, 5f, 6f), Written[1]);
    Assert.Equal(3, s_acquires);
    Assert.Empty(Warnings);
  }

  [Fact]
  public void AGoneObjectIsANoOpUntilItIsBackAndWarnsOncePerLoss()
  {
    var transform = new Transform("1");
    transform.setPosition(1f, 1f, 1f);

    Current[1] = 0;
    Assert.Equal(Vector3.Zero, transform.getPosition());
    transform.setPosition(2f, 2f, 2f);
    Assert.Equal(Vector3.One, Written[1]);
    Assert.Contains("'1'", Assert.Single(Warnings));

    Current[1] = 21;
    Assert.Equal(21f, transform.getPosition().X);

    s_now += 5000;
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
    s_now += 4999;
    new Transform("2").getPosition();
    Assert.DoesNotContain("more were lost", Assert.Single(Warnings));

    s_now += 1;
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
  public void ReadingAndWritingAPositionAllocatesNothing()
  {
    var transform = new Transform("2");
    void Tick()
    {
      for (var i = 0; i < 1000; i++)
      {
        transform.setPosition(transform.getPosition());
      }
    }

    // The first pass acquires the handle.
    Tick();
    var before = GC.GetAllocatedBytesForCurrentThread();
    Tick();

    Assert.Equal(0, GC.GetAllocatedBytesForCurrentThread() - before);
    Assert.Equal(new Vector3(12f, 0f, 0f), Written[2]);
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
  private static void WriteLog(int level, IntPtr message)
  {
    if (level == 3)
    {
      Warnings.Add(Marshal.PtrToStringUTF8(message) ?? "");
    }
  }
}
