using System.Linq;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// DayNightCycle.preview against what fixedUpdate does at the same phase, on a WorldModel and FakeNatives.
[Collection("BridgeInstances")]
public class DayNightCyclePreviewTests : StarterWorldFixture
{
  private static readonly FogSettings AuthoredFog = new() { Color = new Vector3(0.6f, 0.62f, 0.66f), Density = 0.008f };

  private sealed record Shown(Vector3 Position, float[] Color, float Ambient, float Diffuse, float[] Direction,
                              SkySettings Sky, FogSettings Fog);

  private void AddSun(bool light = true)
  {
    _world.Add("sun", "Sun", Vector3.Zero);
    FakeNatives.Set("Environment.has", true);
    FakeNatives.Set("Environment.getSky", default(SkySettings));
    FakeNatives.Set("Environment.getFog", AuthoredFog);
    FakeNatives.Set("Environment.getFog:sun", AuthoredFog);
    FakeNatives.Set("LightRenderer.has", light);
    FakeNatives.Set("LightRenderer.getDiffuse", 0.8f);
    FakeNatives.Set("LightRenderer.getLightType", (int)LightType.Directional);
  }

  private static DayNightCycle NewCycle(float startTime)
  {
    var cycle = new DayNightCycle();
    SetField(cycle, "m_startTime", startTime);
    return cycle;
  }

  private Shown Capture()
  {
    var shown = new Shown(_world.PositionOf("sun"), ArgsOf("LightRenderer.setColor"),
      ArgsOf("LightRenderer.setAmbient")[0], ArgsOf("LightRenderer.setDiffuse")[0],
      ArgsOf("LightRenderer.setDirection"), FakeEnvironmentNatives.SkiesSet.Last(s => s.Uuid == "sun").Sky,
      FakeEnvironmentNatives.FogsSet.Last(f => f.Uuid == "sun").Fog);

    // So the next run has to set everything again from the authored values.
    FakeNatives.Calls.Clear();
    FakeEnvironmentNatives.SkiesSet.Clear();
    FakeEnvironmentNatives.FogsSet.Clear();
    FakeNatives.Set("Environment.getFog:sun", AuthoredFog);
    _world.Place("sun", Vector3.Zero);
    return shown;
  }

  [Theory]
  [InlineData(0.25f)]
  [InlineData(0.5f)]
  [InlineData(0.75f)]
  [InlineData(1.0f)]
  public void PreviewAtAPhaseShowsWhatFixedUpdateShowsStartingThere(float phase)
  {
    AddSun();
    NewCycle(phase).fixedUpdate(0.0f);
    var played = Capture();

    NewCycle(0.1f).preview(phase);
    var previewed = Capture();

    Assert.Equal(played.Position, previewed.Position);
    Assert.Equal(played.Color, previewed.Color);
    Assert.Equal(played.Ambient, previewed.Ambient);
    Assert.Equal(played.Diffuse, previewed.Diffuse);
    Assert.Equal(played.Direction, previewed.Direction);
    Assert.Equal(played.Sky, previewed.Sky);
    Assert.Equal(played.Fog, previewed.Fog);
  }

  [Theory]
  [InlineData(0.3f, 0.3f)]
  [InlineData(1.25f, 0.25f)]
  [InlineData(-0.25f, 0.75f)]
  public void PreviewStartIsTheStartTimeAsAPhase(float startTime, float expected)
  {
    Assert.Equal(expected, NewCycle(startTime).previewStart, 1e-5f);
  }

  [Theory]
  [InlineData("light")]
  [InlineData("renderer")]
  [InlineData("body")]
  [InlineData("fog")]
  public void PreviewLogsNothingWherePlayWarns(string missing)
  {
    if (missing != "light")
    {
      AddSun(light: missing != "renderer");
    }

    FakeNatives.Set("RigidBody.has", missing == "body");
    var cycle = NewCycle(0.25f);
    if (missing == "fog")
    {
      FakeNatives.Set("Environment.getFog:sun", AuthoredFog with { Density = 0.0f });
      SetField(cycle, "m_nightFog", 3.0f);
    }

    cycle.preview(0.25f);
    Assert.Empty(_world.LogCalls);

    cycle.fixedUpdate(0.0f);
    Assert.Single(_world.Warnings);
  }
}
