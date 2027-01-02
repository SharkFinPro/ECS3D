using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Bridge.PreviewSceneScript: which instance a preview runs on, the time it is given, and what a throw leaves behind.
[Collection("BridgeInstances")]
public unsafe class ScenePreviewTests : IDisposable
{
  public class Previewed : SceneScript
  {
    private static readonly List<Previewed> s_previews = new();
    private static float s_start;
    private static bool s_throwing;

    [ExposeToEditor("Level")]
    private float level = 1.0f;

    [ExposeToEditor("Spot")]
    private System.Numerics.Vector2 spot;

    [ExposeToEditor("Day")]
    private DayOfWeek day;

    public float Level
    {
      get => level;
      set => level = value;
    }

    public System.Numerics.Vector2 Spot
    {
      get => spot;
      set => spot = value;
    }

    public DayOfWeek Day
    {
      get => day;
      set => day = value;
    }

    public float SeenTime { get; private set; }
    public int StartCalls { get; private set; }

    public static IReadOnlyList<Previewed> Previews => s_previews;

    public static void Reset()
    {
      s_previews.Clear();
      s_start = 0.4f;
      s_throwing = false;
    }

    public static void StartAt(float start) => s_start = start;

    public static void SetThrowing(bool throwing) => s_throwing = throwing;

    public override float previewStart => s_start;

    public override void start() => StartCalls++;

    public override void preview(float time)
    {
      s_previews.Add(this);
      SeenTime = time;
      level += 1.0f;
      if (s_throwing)
      {
        throw new InvalidOperationException("boom");
      }
    }
  }

  public class Unpreviewed : SceneScript
  {
  }

  public class Lookalike : ScriptBase
  {
    public void preview(float time) => throw new InvalidOperationException("an object script was previewed");
  }

  private const string SceneUuid = "scene-uuid";

  private static readonly List<(int Level, string Message)> LogCalls = new();

  private readonly LogBindings _originalLog = NativeBindings.Log;

  [UnmanagedCallersOnly]
  private static void RecordLog(int level, IntPtr message)
    => LogCalls.Add((level, Marshal.PtrToStringUTF8(message) ?? ""));

  public ScenePreviewTests()
  {
    Bridge.ResetForTests();
    Previewed.Reset();
    LogCalls.Clear();
    NativeBindings.Log = new LogBindings { write = &RecordLog };
  }

  public void Dispose()
  {
    NativeBindings.Log = _originalLog;
    Bridge.ResetForTests();
  }

  private static Previewed Attach()
  {
    var script = new Previewed();
    Bridge.AddInstance(SceneUuid, nameof(Previewed), script);
    return script;
  }

  private static bool Preview(ref float time) => Bridge.PreviewSceneScript(SceneUuid, nameof(Previewed), ref time);

  private static bool Preview()
  {
    var time = 0.5f;
    return Preview(ref time);
  }

  private static int Errors() => LogCalls.FindAll(call => call.Level == 4).Count;

  [Fact]
  public void RunsOnAnotherInstanceWithTheAttachedExposedValues_LeavingTheAttachedOneAlone()
  {
    var attached = Attach();
    attached.Level = 7.0f;
    attached.Spot = new System.Numerics.Vector2(2.0f, 3.0f);
    attached.Day = DayOfWeek.Friday;

    Assert.True(Preview());

    var temporary = Assert.Single(Previewed.Previews);
    Assert.NotSame(attached, temporary);
    Assert.Equal(8.0f, temporary.Level);
    Assert.Equal(attached.Spot, temporary.Spot);
    Assert.Equal(DayOfWeek.Friday, temporary.Day);
    Assert.Equal(SceneUuid, temporary.SceneId);
    Assert.Equal(0, temporary.StartCalls);
    Assert.Equal(7.0f, attached.Level);
    Assert.Equal(0.0f, attached.SeenTime);
    Assert.False(Bridge.IsLive(SceneUuid, nameof(Previewed), temporary));
    Assert.True(Bridge.IsLive(SceneUuid, nameof(Previewed), attached));
  }

  [Theory]
  [InlineData(0.75f, 0.75f)]
  [InlineData(-2.0f, 0.0f)]
  [InlineData(3.0f, 1.0f)]
  [InlineData(float.NaN, 0.4f)]
  [InlineData(float.PositiveInfinity, 0.4f)]
  public void GivesTheAskedTimeClamped_OrPreviewStart_AndWritesItBack(float asked, float used)
  {
    Attach();
    var time = asked;

    Assert.True(Preview(ref time));

    Assert.Equal(used, time);
    Assert.Equal(used, Assert.Single(Previewed.Previews).SeenTime);
  }

  [Theory]
  [InlineData(float.NaN, 0.0f)]
  [InlineData(float.NegativeInfinity, 0.0f)]
  [InlineData(5.0f, 1.0f)]
  public void AnUnusablePreviewStartIsMadeUsable(float start, float used)
  {
    Attach();
    Previewed.StartAt(start);
    var time = float.NaN;

    Assert.True(Preview(ref time));

    Assert.Equal(used, time);
  }

  [Fact]
  public void OnlyAnAttachedSceneScriptThatOverridesPreviewHasOne()
  {
    Attach();
    Bridge.AddInstance(SceneUuid, nameof(Unpreviewed), new Unpreviewed());
    Bridge.AddInstance(SceneUuid, nameof(Lookalike), new Lookalike());
    var time = 0.5f;

    Assert.False(Bridge.PreviewSceneScript(SceneUuid, nameof(Unpreviewed), ref time));
    Assert.False(Bridge.PreviewSceneScript(SceneUuid, nameof(Lookalike), ref time));
    Assert.False(Bridge.PreviewSceneScript("another-scene", nameof(Previewed), ref time));
    Assert.Equal(0, Errors());
    Assert.True(Preview());
  }

  [Fact]
  public void AFaultedSceneScriptIsNotPreviewed()
  {
    Attach();
    Assert.True(Preview());

    Bridge.RunGuarded(SceneUuid, nameof(Previewed), "test", () => throw new InvalidOperationException("fault"));

    Assert.False(Preview());
    Assert.Single(Previewed.Previews);
  }

  [Fact]
  public void AThrowIsLoggedOnceAndDoesNotFaultTheScript_AndASuccessLetsTheNextOneLog()
  {
    var attached = Attach();
    Previewed.SetThrowing(true);

    Assert.False(Preview());
    Assert.False(Preview());
    Assert.Equal(1, Errors());
    Assert.Contains("boom", LogCalls[0].Message);
    Assert.True(Bridge.IsLive(SceneUuid, nameof(Previewed), attached));

    Previewed.SetThrowing(false);
    Assert.True(Preview());
    Previewed.SetThrowing(true);
    Assert.False(Preview());

    Assert.Equal(2, Errors());
  }

  [Fact]
  public void ARemovedScriptThrowsAloudAgain()
  {
    Attach();
    Previewed.SetThrowing(true);
    Assert.False(Preview());

    Bridge.RemoveInstance(SceneUuid, nameof(Previewed));
    Attach();
    Assert.False(Preview());

    Assert.Equal(2, Errors());
  }
}
