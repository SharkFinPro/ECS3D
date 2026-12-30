using System;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

[Collection("BridgeInstances")]
public class ConstantMotionWrapperTests : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  [Fact]
  public void Getters_ReadWhatNativeReturns()
  {
    var motion = new ConstantMotion("obj-1");
    FakeNatives.Set("ConstantMotion.getSpin", new Vector3(1, 2, 3));
    FakeNatives.Set("ConstantMotion.getVelocity", new Vector3(4, 5, 6));
    FakeNatives.Set("ConstantMotion.getPeriod", 7f);
    FakeNatives.Set("ConstantMotion.getRepeat", 1);
    FakeNatives.Set("ConstantMotion.isMoving", true);

    Assert.Equal(new Vector3(1, 2, 3), motion.getSpin());
    Assert.Equal(new Vector3(4, 5, 6), motion.getVelocity());
    Assert.Equal(7f, motion.getPeriod());
    Assert.Equal(MotionRepeat.BackAndForth, motion.getRepeat());
    Assert.True(motion.isMoving());
  }

  [Fact]
  public void Setters_PassTheValueToNative()
  {
    var motion = new ConstantMotion("obj-1");

    motion.setSpin(new Vector3(1, 2, 3));
    motion.setVelocity(new Vector3(4, 5, 6));
    motion.setPeriod(7f);
    motion.setRepeat(MotionRepeat.BackAndForth);

    Assert.Equal(new[]
    {
      "ConstantMotion.setSpin(obj-1,1,2,3)",
      "ConstantMotion.setVelocity(obj-1,4,5,6)",
      "ConstantMotion.setPeriod(obj-1,7)",
      "ConstantMotion.setRepeat(obj-1,1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void TryGetConstantMotion_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("ConstantMotion.has", false);
    Assert.False(World.tryGetConstantMotion("u-7", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("ConstantMotion.has", true);
    Assert.True(World.tryGetConstantMotion("u-7", out var found));

    found.setPeriod(2f);
    Assert.Equal("ConstantMotion.setPeriod(u-7,2)", FakeNatives.Calls[^1]);
  }
}
