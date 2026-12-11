using System;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// The wrapper routes each call to the matching native function with its own uuid and reads values back from
// what native answered.
[Collection("BridgeInstances")]
public class ParticleEmitterWrapperTests : IDisposable
{
  private const string Id = "obj-1";

  private readonly IDisposable _natives = FakeNatives.Install();

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  [Fact]
  public void Reads_AnswerWhatNativeReturnsAndNullEffectAsEmpty()
  {
    var emitter = new ParticleEmitter(Id);
    FakeNatives.SetString("ParticleEmitter.getEffectUUID", null);
    FakeNatives.Set("ParticleEmitter.getPlaying", true);
    FakeNatives.Set("ParticleEmitter.getPlayOnStart", false);
    FakeNatives.Set("ParticleEmitter.getDestroyWhenFinished", true);
    FakeNatives.Set("ParticleEmitter.getRestartSequence", 7u);
    FakeNatives.Set("ParticleEmitter.getSpeed", 2.5f);

    Assert.Equal("", emitter.getEffectUUID());
    Assert.True(emitter.getPlaying());
    Assert.False(emitter.getPlayOnStart());
    Assert.True(emitter.getDestroyWhenFinished());
    Assert.Equal(7u, emitter.getRestartSequence());
    Assert.Equal(2.5f, emitter.getSpeed());

    FakeNatives.SetString("ParticleEmitter.getEffectUUID", "effect-\u00e9");
    Assert.Equal("effect-\u00e9", emitter.getEffectUUID());
  }

  [Fact]
  public void BoolReads_EachGetterAnswersItsOwnNative()
  {
    var emitter = new ParticleEmitter(Id);

    foreach (var pattern in new[] { (true, false, false), (false, true, false), (false, false, true) })
    {
      FakeNatives.Set("ParticleEmitter.getPlaying", pattern.Item1);
      FakeNatives.Set("ParticleEmitter.getPlayOnStart", pattern.Item2);
      FakeNatives.Set("ParticleEmitter.getDestroyWhenFinished", pattern.Item3);

      Assert.Equal(pattern.Item1, emitter.getPlaying());
      Assert.Equal(pattern.Item2, emitter.getPlayOnStart());
      Assert.Equal(pattern.Item3, emitter.getDestroyWhenFinished());
    }
  }

  [Fact]
  public void PlayStopAndRestart_CallTheMatchingNatives()
  {
    var emitter = new ParticleEmitter(Id);

    emitter.play();
    emitter.stop();
    emitter.restart();

    Assert.Equal(new[]
    {
      "ParticleEmitter.setPlaying(obj-1,1)",
      "ParticleEmitter.setPlaying(obj-1,0)",
      "ParticleEmitter.restart(obj-1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void Setters_PassTheirValueToNative()
  {
    var emitter = new ParticleEmitter(Id);

    emitter.setSpeed(3.5f);
    emitter.setPlayOnStart(true);
    emitter.setDestroyWhenFinished(false);
    emitter.setPlaying(true);

    Assert.Equal(new[]
    {
      "ParticleEmitter.setSpeed(obj-1,3.5)",
      "ParticleEmitter.setPlayOnStart(obj-1,1)",
      "ParticleEmitter.setDestroyWhenFinished(obj-1,0)",
      "ParticleEmitter.setPlaying(obj-1,1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void SetEffect_PassesTheUuidAndReturnsTheNativeResult()
  {
    var emitter = new ParticleEmitter(Id);

    FakeNatives.Set("ParticleEmitter.setEffectUUID", true);
    Assert.True(emitter.setEffect("effect-\u00e9"));

    FakeNatives.Set("ParticleEmitter.setEffectUUID", false);
    Assert.False(emitter.setEffect(""));

    Assert.Equal(new[]
    {
      "ParticleEmitter.setEffectUUID(obj-1,effect-\u00e9)",
      "ParticleEmitter.setEffectUUID(obj-1,)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void TryGetParticleEmitter_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("ParticleEmitter.has", false);
    Assert.False(World.tryGetParticleEmitter("u-6", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("ParticleEmitter.has", true);
    Assert.True(World.tryGetParticleEmitter("u-6", out var found));

    found.restart();
    Assert.Equal("ParticleEmitter.restart(u-6)", FakeNatives.Calls[^1]);
  }
}
