using System;
using System.Linq;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// The fog half of DayNightCycle, against a WorldModel and FakeNatives.
[Collection("BridgeInstances")]
public class DayNightCycleFogTests : StarterWorldFixture
{
  private const float Density = 0.2f;

  private static readonly FogSettings Authored = new()
  {
    Color = new Vector3(0.5f, 0.6f, 0.7f),
    Density = Density,
    HeightFalloff = 0.1f,
    BaseHeight = 3f,
    Anisotropy = 0.4f,
    MaxDistance = 500f,
    AmbientIntensity = 0.3f
  };

  private DayNightCycle NewCycle(float startTime, float density = Density, bool environment = true)
  {
    _world.Add("sun", "Sun", Vector3.Zero);
    FakeNatives.Set("Environment.has", environment);
    FakeNatives.Set("Environment.getFog", Authored with { Density = density });
    var cycle = new DayNightCycle();
    SetField(cycle, "m_startTime", startTime);
    return cycle;
  }

  private static FogSettings LastFog(string uuid = "sun") =>
    FakeEnvironmentNatives.FogsSet.Last(f => f.Uuid == uuid).Fog;

  [Theory]
  [InlineData(0.25f, 1.0f)]
  [InlineData(0.0f, 1.5f)]
  [InlineData(0.5f, 1.5f)]
  [InlineData(0.75f, 1.25f)]
  public void TheDensityIsScaledByTheTimeOfDay_AndNothingElseChanges(float startTime, float multiplier)
  {
    NewCycle(startTime).fixedUpdate(0.0f);

    var fog = LastFog();
    Assert.Equal(Density * multiplier, fog.Density, 1e-5f);
    Assert.Equal(Authored, fog with { Density = Density });
  }

  [Fact]
  public void AWholeDay_ChangesTheDensityWithoutAnyJump()
  {
    // Height moves at most 0.00105 a tick, and the multiplier at most 2.2 per unit of height.
    const float bound = Density * 0.0025f;
    var cycle = NewCycle(0.0f);
    cycle.fixedUpdate(0.0f);
    var previous = LastFog().Density;
    var lowest = previous;
    var highest = previous;

    for (var tick = 0; tick < 6000; tick++)
    {
      cycle.fixedUpdate(0.02f);
      var current = LastFog().Density;
      var change = MathF.Abs(current - previous);
      Assert.True(change <= bound, $"density changed by {change} at tick {tick}");
      lowest = MathF.Min(lowest, current);
      highest = MathF.Max(highest, current);
      previous = current;
      FakeNatives.Calls.Clear();
      FakeEnvironmentNatives.FogsSet.Clear();
    }

    Assert.Equal(Density, lowest, 1e-4f);
    Assert.Equal(Density * 1.5f, highest, 1e-4f);
  }

  [Fact]
  public void TheAuthoredFogIsReadOnce_SoScalingDoesNotCompound()
  {
    var cycle = NewCycle(0.0f);
    cycle.fixedUpdate(0.0f);
    FakeNatives.Set("Environment.getFog", LastFog());

    cycle.fixedUpdate(0.0f);

    Assert.Equal(Density * 1.5f, LastFog().Density, 1e-5f);
    Assert.Equal(1, FakeNatives.Calls.Count(c => c == "Environment.getFog(sun)"));
  }

  [Theory]
  [InlineData("m_dayFog", 0.25f)]
  [InlineData("m_duskFog", 0.0f)]
  [InlineData("m_nightFog", 0.75f)]
  public void ANegativeMultiplier_CountsAsZero_AndStoppingStillRestores(string field, float startTime)
  {
    var cycle = NewCycle(startTime);
    SetField(cycle, field, -2.0f);

    cycle.fixedUpdate(0.0f);
    Assert.Equal(0.0f, LastFog().Density, 1e-5f);

    cycle.stop();
    Assert.Equal(Authored, LastFog());
  }

  [Fact]
  public void WithoutAuthoredDensity_TheFogIsNeverSet()
  {
    var cycle = NewCycle(0.75f, density: 0.0f);
    _world.Add("moon", "Moon", Vector3.Zero);

    cycle.fixedUpdate(0.0f);
    cycle.fixedUpdate(30.0f);
    SetField(cycle, "m_light", "Moon");
    cycle.fixedUpdate(0.0f);
    cycle.stop();

    Assert.Empty(FakeEnvironmentNatives.FogsSet);
  }

  [Fact]
  public void Stopping_RestoresTheAuthoredFog()
  {
    var cycle = NewCycle(0.75f);
    cycle.fixedUpdate(0.0f);

    cycle.stop();

    Assert.Equal(Authored, LastFog());
  }

  [Fact]
  public void ChangingTheLightName_RestoresThePreviousFog()
  {
    var cycle = NewCycle(0.75f);
    _world.Add("moon", "Moon", Vector3.Zero);
    cycle.fixedUpdate(0.0f);

    SetField(cycle, "m_light", "Moon");
    cycle.fixedUpdate(0.0f);

    Assert.Equal(Authored, LastFog());
    Assert.Equal(Density * 1.25f, LastFog("moon").Density, 1e-5f);
  }

  [Fact]
  public void WithoutAnEnvironment_NoFogIsReadOrSet()
  {
    var cycle = NewCycle(0.25f, environment: false);

    cycle.fixedUpdate(0.0f);
    cycle.stop();

    Assert.Empty(FakeEnvironmentNatives.FogsSet);
    Assert.DoesNotContain("Environment.getFog(sun)", FakeNatives.Calls);
  }
}
