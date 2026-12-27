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
    Edit(Authored with { Density = density });
    FakeEnvironmentNatives.StoreFog = fog => fog;
    var cycle = new DayNightCycle();
    SetField(cycle, "m_startTime", startTime);
    return cycle;
  }

  private static FogSettings LastFog(string uuid = "sun") =>
    FakeEnvironmentNatives.FogsSet.Last(f => f.Uuid == uuid).Fog;

  private static FogSettings Current() => FakeNatives.Get<FogSettings>("Environment.getFog:sun");

  private static void Edit(FogSettings fog) => FakeNatives.Set("Environment.getFog:sun", fog);

  private static void EditDensity(float density) => Edit(Current() with { Density = density });

  private int FogWarnings() => _world.Warnings.Count(w => w.Contains("no fog to scale"));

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
  public void ReadingBackItsOwnFog_DoesNotCompoundTheScale()
  {
    var cycle = NewCycle(0.0f);

    for (var tick = 0; tick < 100; tick++)
    {
      cycle.fixedUpdate(0.0f);
    }

    Assert.Equal(Density * 1.5f, LastFog().Density, 1e-5f);
  }

  [Fact]
  public void ADensitySetDuringPlay_IsWhatShows_AndIsScaledFromThenOn()
  {
    var cycle = NewCycle(0.75f);
    cycle.fixedUpdate(0.0f);

    EditDensity(0.05f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(0.05f, LastFog().Density, 1e-6f);

    cycle.fixedUpdate(30.0f);
    Assert.Equal(0.05f / 1.25f * 1.5f, LastFog().Density, 1e-6f);
  }

  [Fact]
  public void SettingAnEarlierDensityAgain_IsStillAnEdit()
  {
    var cycle = NewCycle(0.25f);
    cycle.fixedUpdate(0.0f);

    EditDensity(0.05f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(0.05f, LastFog().Density, 1e-6f);

    EditDensity(Density);
    cycle.fixedUpdate(0.0f);

    Assert.Equal(Density, LastFog().Density, 1e-6f);
  }

  [Fact]
  public void EveryOtherFieldEditedDuringPlay_IsKept_AlsoAfterStop()
  {
    var cycle = NewCycle(0.75f);
    cycle.fixedUpdate(0.0f);
    Func<FogSettings, FogSettings>[] edits =
    {
      fog => fog with { Color = new Vector3(0.1f, 0.2f, 0.3f) },
      fog => fog with { HeightFalloff = 0.7f },
      fog => fog with { BaseHeight = -2f },
      fog => fog with { Anisotropy = -0.5f },
      fog => fog with { MaxDistance = 90f },
      fog => fog with { AmbientIntensity = 2f }
    };
    var expected = Authored;

    foreach (var edit in edits)
    {
      expected = edit(expected);
      Edit(edit(Current()));
      cycle.fixedUpdate(0.0f);

      Assert.Equal(expected with { Density = LastFog().Density }, LastFog());
      Assert.Equal(Density * 1.25f, LastFog().Density, 1e-5f);
    }

    cycle.stop();
    Assert.Equal(expected with { Density = LastFog().Density }, LastFog());
    Assert.Equal(Density, LastFog().Density, 1e-5f);
  }

  [Fact]
  public void AnEditCarryingADensityFromTicksAgo_DoesNotMoveTheBase()
  {
    const int ticks = 600;
    var untouched = NewCycle(0.0f);
    for (var tick = 0; tick < ticks; tick++)
    {
      untouched.fixedUpdate(0.1f);
    }

    var expected = FakeEnvironmentNatives.FogsSet.Select(f => f.Fog.Density).ToArray();
    FakeEnvironmentNatives.FogsSet.Clear();
    Edit(Authored);
    var edited = new DayNightCycle();
    SetField(edited, "m_startTime", 0.0f);
    var color = Authored.Color;

    for (var tick = 0; tick < ticks; tick++)
    {
      if (tick >= 40 && tick % 10 == 0)
      {
        color = new Vector3(tick / (float)ticks, 0.5f, 0.5f);
        Edit(FakeEnvironmentNatives.FogsSet[tick - 40].Fog with { Color = color });
      }

      edited.fixedUpdate(0.1f);
    }

    Assert.Equal(expected, FakeEnvironmentNatives.FogsSet.Select(f => f.Fog.Density));
    Assert.Equal(color, LastFog().Color);
  }

  [Fact]
  public void FogCanBeTurnedOnAndOffDuringPlay()
  {
    var cycle = NewCycle(0.75f, density: 0.0f);
    cycle.fixedUpdate(0.0f);
    Assert.Empty(FakeEnvironmentNatives.FogsSet);

    EditDensity(0.05f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(0.05f, LastFog().Density, 1e-6f);

    EditDensity(0.0f);
    FakeEnvironmentNatives.FogsSet.Clear();
    cycle.fixedUpdate(0.0f);
    cycle.fixedUpdate(30.0f);
    Assert.Empty(FakeEnvironmentNatives.FogsSet);
    Assert.Equal(0.0f, Current().Density);

    EditDensity(0.05f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(0.05f, LastFog().Density, 1e-6f);
  }

  [Fact]
  public void ADensityClampedByTheEngine_IsNotTakenForAnEdit()
  {
    var cycle = NewCycle(0.0f);
    FakeEnvironmentNatives.StoreFog = fog => fog with { Density = MathF.Min(fog.Density, 0.25f) };
    cycle.fixedUpdate(0.0f);
    cycle.fixedUpdate(0.0f);

    cycle.fixedUpdate(30.0f);

    Assert.Equal(Density, LastFog().Density, 1e-5f);
  }

  [Theory]
  [InlineData(0.0f)]
  [InlineData(0.001f)]
  public void ADensitySetWhileTheMultiplierIsZeroOrNearly_IsTheAuthoredOne(float multiplier)
  {
    var cycle = NewCycle(0.75f);
    SetField(cycle, "m_nightFog", multiplier);
    cycle.fixedUpdate(0.0f);

    EditDensity(0.05f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(0.05f * multiplier, LastFog().Density, 1e-6f);

    cycle.fixedUpdate(30.0f);
    Assert.Equal(0.05f * 1.5f, LastFog().Density, 1e-6f);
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
  public void Stopping_RestoresTheDensitySetDuringPlay()
  {
    var cycle = NewCycle(0.75f);
    cycle.fixedUpdate(0.0f);
    EditDensity(0.05f);
    cycle.fixedUpdate(0.0f);

    cycle.stop();

    Assert.Equal(0.05f / 1.25f, LastFog().Density, 1e-6f);
  }

  [Fact]
  public void ChangingTheLightName_KeepsAnEditNotYetSeen()
  {
    var cycle = NewCycle(0.75f);
    _world.Add("moon", "Moon", Vector3.Zero);
    cycle.fixedUpdate(0.0f);

    EditDensity(0.05f);
    SetField(cycle, "m_light", "Moon");
    cycle.fixedUpdate(0.0f);

    Assert.Equal(0.05f / 1.25f, LastFog().Density, 1e-6f);
  }

  [Fact]
  public void WithoutFog_ChangingAMultiplierWarnsOnce_AndAgainOnlyAfterFogWasOn()
  {
    var cycle = NewCycle(0.25f, density: 0.0f);
    cycle.fixedUpdate(0.0f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(0, FogWarnings());

    SetField(cycle, "m_dayFog", 3.0f);
    cycle.fixedUpdate(0.0f);
    SetField(cycle, "m_nightFog", 3.0f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(1, FogWarnings());

    EditDensity(0.05f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(1, FogWarnings());

    EditDensity(0.0f);
    cycle.fixedUpdate(0.0f);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(2, FogWarnings());
  }

  [Theory]
  [InlineData(0.0f, 1)]
  [InlineData(Density, 0)]
  public void AMultiplierAlreadyChangedAtTheStart_WarnsOnceWithoutFog(float density, int warnings)
  {
    var cycle = NewCycle(0.25f, density);
    SetField(cycle, "m_duskFog", 4.0f);

    cycle.fixedUpdate(0.0f);
    cycle.fixedUpdate(0.0f);

    Assert.Equal(warnings, FogWarnings());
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
  public void WithoutAnEnvironment_AChangedMultiplierWarnsOnce()
  {
    var cycle = NewCycle(0.25f, environment: false);
    cycle.fixedUpdate(0.0f);
    Assert.Equal(0, FogWarnings());

    SetField(cycle, "m_dayFog", 3.0f);
    cycle.fixedUpdate(0.0f);
    cycle.fixedUpdate(0.0f);

    Assert.Equal(1, FogWarnings());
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
