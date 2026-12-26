using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// The sky half of DayNightCycle, against a WorldModel and FakeNatives.
[Collection("BridgeInstances")]
public class DayNightCycleSkyTests : StarterWorldFixture
{
  private static readonly Vector3 DayZenith = new(0.118f, 0.490f, 0.784f);
  private static readonly Vector3 DayHorizon = new(0.902f, 0.949f, 1.0f);
  private static readonly Vector3 DuskZenith = new(0.16f, 0.20f, 0.42f);
  private static readonly Vector3 DuskHorizon = new(0.98f, 0.52f, 0.26f);
  private static readonly Vector3 NightZenith = new(0.012f, 0.022f, 0.065f);
  private static readonly Vector3 NightHorizon = new(0.055f, 0.095f, 0.190f);

  private static readonly SkySettings Authored = new()
  {
    ZenithColor = new Vector3(0.1f, 0.2f, 0.3f),
    DiscDirection = Vector3.UnitY,
    DiscRadius = 7f,
    StarDensity = 0.4f
  };

  private DayNightCycle NewCycle(float startTime, bool environment = true, bool light = true)
  {
    _world.Add("sun", "Sun", Vector3.Zero);
    FakeNatives.Set("Environment.has", environment);
    FakeNatives.Set("Environment.getSky", Authored);
    FakeNatives.Set("LightRenderer.has", light);
    FakeNatives.Set("LightRenderer.getDiffuse", 0.8f);
    var cycle = new DayNightCycle();
    SetField(cycle, "m_startTime", startTime);
    return cycle;
  }

  private static float PhaseAt(float height) => MathF.Asin(height) / (2.0f * MathF.PI);

  private static SkySettings LastSky(string uuid = "sun") =>
    FakeEnvironmentNatives.SkiesSet.Last(s => s.Uuid == uuid).Sky;

  private SkySettings SkyAt(float startTime)
  {
    NewCycle(startTime).fixedUpdate(0.0f);
    return LastSky();
  }

  [Fact]
  public void Noon_HasTheDayColors_NoStars_AndTheSunTowardTheLight()
  {
    var sky = SkyAt(0.25f);

    AssertVec(DayZenith, sky.ZenithColor);
    AssertVec(DayHorizon, sky.HorizonColor);
    AssertVec(DayZenith, sky.GroundColor);
    Assert.Equal(6.0f, sky.HorizonFalloff, 1e-4f);
    Assert.Equal(0.0f, sky.StarIntensity, 1e-4f);
    Assert.Equal(0.05f, sky.StarDensity, 1e-4f);
    AssertVec(Vector3.UnitY, sky.DiscDirection);
    Assert.Equal(2.0f, sky.DiscRadius, 1e-4f);
    Assert.Equal(0.3f, sky.DiscGlow, 1e-4f);
    Assert.Equal(200.0f, sky.DiscGlowFalloff, 1e-3f);
    AssertVec(new Vector3(1.0f, 0.98f, 0.92f), sky.DiscColor);
  }

  [Theory]
  [InlineData(0.0f)]
  [InlineData(0.5f)]
  public void TheHorizon_HasTheDuskColors_AtSunriseAndSunset(float startTime)
  {
    var sky = SkyAt(startTime);

    AssertVec(DuskZenith, sky.ZenithColor);
    AssertVec(DuskHorizon, sky.HorizonColor);
    Assert.Equal(5.0f, sky.HorizonFalloff, 1e-4f);
    Assert.Equal(2.0f, sky.DiscRadius, 1e-4f);
    Assert.Equal(0.45f, sky.DiscGlow, 1e-4f);
    Assert.Equal(24.0f, sky.DiscGlowFalloff, 1e-3f);
    AssertVec(new Vector3(1.0f, 0.88f, 0.62f), sky.DiscColor);
  }

  [Fact]
  public void Midnight_HasTheNightColors_FullStars_AndAMoonOppositeTheSun()
  {
    var sky = SkyAt(0.75f);

    AssertVec(NightZenith, sky.ZenithColor);
    AssertVec(NightHorizon, sky.HorizonColor);
    Assert.Equal(4.0f, sky.HorizonFalloff, 1e-4f);
    Assert.Equal(1.0f, sky.StarIntensity, 1e-4f);
    AssertVec(Vector3.UnitY, sky.DiscDirection);
    Assert.Equal(1.5f, sky.DiscRadius, 1e-4f);
    Assert.Equal(0.12f, sky.DiscGlow, 1e-4f);
    Assert.Equal(80.0f, sky.DiscGlowFalloff, 1e-3f);
    AssertVec(new Vector3(0.90f, 0.92f, 1.0f), sky.DiscColor);
  }

  [Fact]
  public void DeepTwilight_HasSomeStars_AndColorsBetweenNightAndDusk()
  {
    var sky = SkyAt(PhaseAt(-0.2f));

    Assert.InRange(sky.StarIntensity, 0.1f, 0.9f);
    Assert.InRange(sky.HorizonColor.X, NightHorizon.X + 0.1f, DuskHorizon.X - 0.1f);
    Assert.InRange(sky.ZenithColor.Z, NightZenith.Z + 0.05f, DuskZenith.Z - 0.05f);
  }

  [Theory]
  [InlineData(-0.119f)]
  [InlineData(-0.121f)]
  public void TheDiscIsNearlyGone_WhereItChangesFromSunToMoon(float height)
  {
    var sky = SkyAt(PhaseAt(height));

    Assert.InRange(sky.DiscRadius, 0.0f, 0.01f);
    Assert.InRange(sky.DiscGlow, 0.0f, 0.01f);
  }

  private static float[] Channels(SkySettings sky) => new[]
  {
    sky.ZenithColor.X, sky.ZenithColor.Y, sky.ZenithColor.Z, sky.HorizonColor.X, sky.HorizonColor.Y,
    sky.HorizonColor.Z, sky.StarIntensity, sky.DiscRadius, sky.DiscGlow
  };

  [Fact]
  public void AWholeDay_ChangesTheSkyWithoutAnyJump()
  {
    // Height moves at most 0.00105 a tick. Each bound is the steepest smoothstep (1.5 / width) times its range
    // times that, with some headroom.
    float[] bounds = { 0.007f, 0.007f, 0.007f, 0.007f, 0.007f, 0.007f, 0.012f, 0.045f, 0.012f };
    var cycle = NewCycle(0.0f);
    cycle.fixedUpdate(0.0f);
    var previous = Channels(LastSky());
    var lowest = (float[])previous.Clone();
    var highest = (float[])previous.Clone();

    for (var tick = 0; tick < 6000; tick++)
    {
      cycle.fixedUpdate(0.02f);
      var current = Channels(LastSky());
      for (var i = 0; i < current.Length; i++)
      {
        var change = MathF.Abs(current[i] - previous[i]);
        Assert.True(change <= bounds[i], $"channel {i} changed by {change} at tick {tick}");
        lowest[i] = MathF.Min(lowest[i], current[i]);
        highest[i] = MathF.Max(highest[i], current[i]);
      }

      previous = current;
      FakeNatives.Calls.Clear();
      FakeEnvironmentNatives.SkiesSet.Clear();
    }

    float[] spans = { 0.1f, 0.4f, 0.7f, 0.9f, 0.8f, 0.8f, 0.99f, 1.9f, 0.4f };
    for (var i = 0; i < spans.Length; i++)
    {
      Assert.True(highest[i] - lowest[i] >= spans[i], $"channel {i} only spanned {highest[i] - lowest[i]}");
    }
  }

  [Fact]
  public void WithoutAnEnvironment_NoSkyIsSet_AndTheLightStillChanges()
  {
    var cycle = NewCycle(0.25f, environment: false);

    cycle.fixedUpdate(0.0f);
    cycle.stop();

    Assert.Empty(FakeEnvironmentNatives.SkiesSet);
    Assert.Contains(FakeNatives.Calls, c => c.StartsWith("LightRenderer.setColor(", StringComparison.Ordinal));
    Assert.Empty(_world.Warnings);
  }

  [Fact]
  public void WithoutALightRenderer_TheSkyStillChanges_AndStoppingRestoresIt()
  {
    var cycle = NewCycle(0.25f, light: false);

    cycle.fixedUpdate(0.0f);
    AssertVec(DayZenith, LastSky().ZenithColor);

    cycle.stop();

    Assert.Equal(Authored, LastSky());
  }

  [Fact]
  public void Stopping_RestoresTheSkyCapturedBeforeTheFirstChange()
  {
    var cycle = NewCycle(0.25f);
    cycle.fixedUpdate(0.0f);
    FakeNatives.Set("Environment.getSky", LastSky());
    cycle.fixedUpdate(30.0f);

    cycle.stop();

    Assert.Equal(Authored, LastSky());
  }

  [Fact]
  public void ChangingTheLightName_RestoresThePreviousSky()
  {
    var cycle = NewCycle(0.75f);
    _world.Add("moon", "Moon", Vector3.Zero);
    cycle.fixedUpdate(0.0f);
    AssertVec(NightZenith, LastSky().ZenithColor);

    SetField(cycle, "m_light", "Moon");
    cycle.fixedUpdate(0.0f);

    Assert.Equal(Authored, LastSky());
    AssertVec(NightZenith, LastSky("moon").ZenithColor);
  }

  [Fact]
  public void ANegativeStarBrightness_GivesNoStars()
  {
    var cycle = NewCycle(0.75f);
    SetField(cycle, "m_starBrightness", -2.0f);

    cycle.fixedUpdate(0.0f);

    Assert.Equal(0.0f, LastSky().StarIntensity);
  }

  [Fact]
  public void AZeroArcRadius_LeavesTheAuthoredDisc_AndStaysFinite()
  {
    var cycle = NewCycle(0.25f);
    SetField(cycle, "m_arcRadius", 0.0f);

    cycle.fixedUpdate(0.0f);

    var sky = LastSky();
    Assert.Equal(Authored.DiscDirection, sky.DiscDirection);
    Assert.Equal(Authored.DiscRadius, sky.DiscRadius);
    Assert.All(Channels(sky), value => Assert.True(float.IsFinite(value)));
  }
}
