using System;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// The wrapper routes each call to the matching native function with its own uuid and reads values back from
// what native answered.
[Collection("BridgeInstances")]
public class AudioSourceWrapperTests : IDisposable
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
  public void Reads_AnswerWhatNativeReturnsAndNullClipAsEmpty()
  {
    var source = new AudioSource(Id);
    FakeNatives.SetString("AudioSource.getClipUUID", null);
    FakeNatives.Set("AudioSource.getGroup", (byte)2);
    FakeNatives.Set("AudioSource.getVolume", 0.25f);
    FakeNatives.Set("AudioSource.getPitch", 1.5f);
    FakeNatives.Set("AudioSource.getMinDistance", 3.5f);
    FakeNatives.Set("AudioSource.getMaxDistance", 7.5f);
    FakeNatives.Set("AudioSource.getRestartSequence", 7u);

    Assert.Equal("", source.getClipUUID());
    Assert.Equal(AudioGroup.Voice, source.getGroup());
    Assert.Equal(0.25f, source.getVolume());
    Assert.Equal(1.5f, source.getPitch());
    Assert.Equal(3.5f, source.getMinDistance());
    Assert.Equal(7.5f, source.getMaxDistance());
    Assert.Equal(7u, source.getRestartSequence());

    FakeNatives.SetString("AudioSource.getClipUUID", "clip-\u00e9");
    Assert.Equal("clip-\u00e9", source.getClipUUID());
  }

  [Theory]
  [InlineData("AudioSource.getLoop")]
  [InlineData("AudioSource.getSpatial")]
  [InlineData("AudioSource.getPlayOnStart")]
  [InlineData("AudioSource.getPlaying")]
  public void BoolReads_EachGetterAnswersItsOwnNative(string answering)
  {
    var source = new AudioSource(Id);
    FakeNatives.Set(answering, true);

    Assert.Equal(answering == "AudioSource.getLoop", source.getLoop());
    Assert.Equal(answering == "AudioSource.getSpatial", source.getSpatial());
    Assert.Equal(answering == "AudioSource.getPlayOnStart", source.getPlayOnStart());
    Assert.Equal(answering == "AudioSource.getPlaying", source.getPlaying());
  }

  [Fact]
  public void PlayStopAndRestart_CallTheMatchingNatives()
  {
    var source = new AudioSource(Id);

    source.play();
    source.stop();
    source.restart();

    Assert.Equal(new[]
    {
      "AudioSource.setPlaying(obj-1,1)",
      "AudioSource.setPlaying(obj-1,0)",
      "AudioSource.restart(obj-1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void AmbienceGroup_PassesAsTheNativeValue()
  {
    new AudioSource(Id).setGroup(AudioGroup.Ambience);

    Assert.Equal(new[] { "AudioSource.setGroup(obj-1,3)" }, FakeNatives.Calls);
  }

  [Fact]
  public void Setters_PassTheirValueToNative()
  {
    var source = new AudioSource(Id);

    source.setGroup(AudioGroup.Voice);
    source.setLoop(true);
    source.setVolume(0.5f);
    source.setPitch(2.5f);
    source.setSpatial(false);
    source.setMinDistance(3.5f);
    source.setMaxDistance(7.5f);
    source.setPlayOnStart(true);
    source.setPlaying(false);

    Assert.Equal(new[]
    {
      "AudioSource.setGroup(obj-1,2)",
      "AudioSource.setLoop(obj-1,1)",
      "AudioSource.setVolume(obj-1,0.5)",
      "AudioSource.setPitch(obj-1,2.5)",
      "AudioSource.setSpatial(obj-1,0)",
      "AudioSource.setMinDistance(obj-1,3.5)",
      "AudioSource.setMaxDistance(obj-1,7.5)",
      "AudioSource.setPlayOnStart(obj-1,1)",
      "AudioSource.setPlaying(obj-1,0)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void SetClip_PassesTheUuidAndReturnsTheNativeResult()
  {
    var source = new AudioSource(Id);

    FakeNatives.Set("AudioSource.setClipUUID", true);
    Assert.True(source.setClip("clip-\u00e9"));

    FakeNatives.Set("AudioSource.setClipUUID", false);
    Assert.False(source.setClip(""));

    Assert.Equal(new[]
    {
      "AudioSource.setClipUUID(obj-1,clip-\u00e9)",
      "AudioSource.setClipUUID(obj-1,)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void TryGetAudioSource_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("AudioSource.has", false);
    Assert.False(World.tryGetAudioSource("u-6", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("AudioSource.has", true);
    Assert.True(World.tryGetAudioSource("u-6", out var found));

    found.restart();
    Assert.Equal("AudioSource.restart(u-6)", FakeNatives.Calls[^1]);
  }
}
