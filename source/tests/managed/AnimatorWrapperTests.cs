using System;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

[Collection("BridgeInstances")]
public class AnimatorWrapperTests : IDisposable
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
    var animator = new Animator("obj-1");
    FakeNatives.Set("Animator.getSpeed", 2f);
    FakeNatives.Set("Animator.getPhase", 0.25f);
    FakeNatives.Set("Animator.getLoop", true);
    FakeNatives.Set("Animator.isFinished", true);
    FakeNatives.SetString("Animator.getClipName", "run");

    Assert.Equal(2f, animator.getSpeed());
    Assert.Equal(0.25f, animator.getPhase());
    Assert.True(animator.getLoop());
    Assert.True(animator.isFinished());
    Assert.Equal("run", animator.getClipName());

    FakeNatives.SetString("Animator.getClipName", null);
    Assert.Equal("", animator.getClipName());
  }

  [Fact]
  public void Calls_PassTheirArgumentsToNative()
  {
    var animator = new Animator("obj-1");

    Assert.False(animator.play("run"));
    FakeNatives.Set("Animator.play", true);
    Assert.True(animator.play("walk", 0.5f, 0.25f));
    Assert.False(animator.playClip("c-1"));
    FakeNatives.Set("Animator.playClip", true);
    Assert.True(animator.playClip("c-2", 0f, 1f));
    animator.stop();
    animator.stop(0.5f);
    animator.setSpeed(-1.5f);
    animator.setPhase(0.5f);
    animator.setPhase(0.25f, 2f);
    animator.setLoop(true);
    animator.setLoop(false);

    // A start phase that was not given crosses as NaN.
    Assert.Equal(new[]
    {
      "Animator.play(obj-1,run,0.2,NaN)",
      "Animator.play(obj-1,walk,0.5,0.25)",
      "Animator.playClip(obj-1,c-1,0.2,NaN)",
      "Animator.playClip(obj-1,c-2,0,1)",
      "Animator.stop(obj-1,0.2)",
      "Animator.stop(obj-1,0.5)",
      "Animator.setSpeed(obj-1,-1.5)",
      "Animator.setPhase(obj-1,0.5,0)",
      "Animator.setPhase(obj-1,0.25,2)",
      "Animator.setLoop(obj-1,1)",
      "Animator.setLoop(obj-1,0)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void TryGetAnimator_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("Animator.has", false);
    Assert.False(World.tryGetAnimator("u-7", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("Animator.has", true);
    Assert.True(World.tryGetAnimator("u-7", out var found));

    found.stop(0f);
    Assert.Equal("Animator.stop(u-7,0)", FakeNatives.Calls[^1]);
  }
}
