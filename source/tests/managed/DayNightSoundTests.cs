using System;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// DayNightSound against FakeNatives.
[Collection("BridgeInstances")]
public class DayNightSoundTests : SoundScriptFixture
{
  private const float Dt = 0.02f;

  private static DayNightSound NewSound(bool atNight = false, bool sunPresent = true)
  {
    Authored(0.5f, 1.0f);
    if (sunPresent)
    {
      FakeNatives.SetString("World.findObjectByName:Sun", "sun");
      FakeNatives.Set("World.objectExists:sun", true);
      FakeNatives.Set("LightRenderer.has", true);
      FakeNatives.Set("LightRenderer.getLightType", (int)LightType.Directional);
    }

    var sound = new DayNightSound { EntityId = "birds" };
    SetField(sound, "m_atNight", atNight);
    sound.start();
    return sound;
  }

  // Lights the scene from a sun at this height and ticks once.
  private static float VolumeAt(DayNightSound sound, float height)
  {
    var across = MathF.Sqrt(1.0f - height * height);
    FakeNatives.Set("LightRenderer.getDirection", new Vector3(across, -height, 0.0f) * 3.0f);
    sound.fixedUpdate(Dt);
    return Last("AudioSource.setVolume");
  }

  [Theory]
  [InlineData(false, 1.0f, 0.5f)]
  [InlineData(false, 0.0f, 0.25f)]
  [InlineData(false, -1.0f, 0.0f)]
  [InlineData(true, 1.0f, 0.0f)]
  [InlineData(true, 0.0f, 0.25f)]
  [InlineData(true, -1.0f, 0.5f)]
  public void TheVolumeFollowsTheSunsHeight(bool atNight, float height, float volume)
  {
    var sound = NewSound(atNight);

    Assert.Equal(volume, VolumeAt(sound, height), 1e-4f);
  }

  [Fact]
  public void TheFadeIsASmoothstepAcrossTheFadeHeight()
  {
    var sound = NewSound();

    // A quarter of the way from -0.15 to 0.15 smoothsteps to 10/64.
    Assert.Equal(0.5f * 10.0f / 64.0f, VolumeAt(sound, -0.075f), 1e-4f);
  }

  [Theory]
  [InlineData(0.0f)]
  [InlineData(-1.0f)]
  public void ANonPositiveFadeHeightSwitchesAtTheHorizon(float fadeHeight)
  {
    var sound = NewSound();
    SetField(sound, "m_fadeHeight", fadeHeight);

    Assert.Equal(0.5f, VolumeAt(sound, 0.01f), 1e-4f);
    Assert.Equal(0.0f, VolumeAt(sound, -0.01f));
  }

  [Fact]
  public void NothingIsSentAgainWhileTheLevelHolds()
  {
    var sound = NewSound();
    VolumeAt(sound, 0.8f);
    var calls = Count("AudioSource.setVolume");

    VolumeAt(sound, 0.8f);
    VolumeAt(sound, 0.9f);

    Assert.Equal(calls, Count("AudioSource.setVolume"));
  }

  [Fact]
  public void ItIsSilentUntilTheLightIsFound_AndWarnsOnce()
  {
    var sound = NewSound(sunPresent: false);

    for (var tick = 0; tick < 100; tick++)
    {
      sound.fixedUpdate(Dt);
    }

    Assert.Equal(1, Count("AudioSource.setVolume"));
    Assert.Equal(0.0f, Last("AudioSource.setVolume"));
    Assert.Single(Warnings());
  }

  [Fact]
  public void ALightWithoutALightRendererWarnsOnce()
  {
    var sound = NewSound();
    FakeNatives.Set("LightRenderer.has", false);

    sound.fixedUpdate(Dt);
    sound.fixedUpdate(Dt);

    Assert.Single(Warnings());
    Assert.Equal(1, Count("AudioSource.setVolume"));
  }

  [Fact]
  public void APointLightWarnsOnceAndSilencesTheSource()
  {
    var sound = NewSound();
    Assert.Equal(0.5f, VolumeAt(sound, 1.0f), 1e-4f);

    FakeNatives.Set("LightRenderer.getLightType", (int)LightType.Point);

    Assert.Equal(0.0f, VolumeAt(sound, 1.0f));
    Assert.Equal(0.0f, VolumeAt(sound, 1.0f));
    Assert.Single(Warnings());
  }

  [Fact]
  public void WithoutAnAudioSourceItWarnsOnceAndDoesNothing()
  {
    FakeNatives.Set("AudioSource.has", false);
    var sound = NewSound();

    sound.fixedUpdate(Dt);
    sound.fixedUpdate(Dt);

    Assert.Single(Warnings());
    Assert.Equal(0, Count("AudioSource.setVolume"));
  }
}
