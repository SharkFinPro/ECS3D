using System;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

[Collection("BridgeInstances")]
public class AudioListenerWrapperTests : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  [Fact]
  public void Active_ReadsWhatNativeReturnsAndPassesTheValueSet()
  {
    var listener = new AudioListener("obj-1");

    FakeNatives.Set("AudioListener.getActive", true);
    Assert.True(listener.getActive());
    FakeNatives.Set("AudioListener.getActive", false);
    Assert.False(listener.getActive());

    FakeNatives.Calls.Clear();
    listener.setActive(true);
    listener.setActive(false);

    Assert.Equal(new[] { "AudioListener.setActive(obj-1,1)", "AudioListener.setActive(obj-1,0)" }, FakeNatives.Calls);
  }

  [Fact]
  public void TryGetAudioListener_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("AudioListener.has", false);
    Assert.False(World.tryGetAudioListener("u-6", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("AudioListener.has", true);
    Assert.True(World.tryGetAudioListener("u-6", out var found));

    found.setActive(true);
    Assert.Equal("AudioListener.setActive(u-6,1)", FakeNatives.Calls[^1]);
  }
}
