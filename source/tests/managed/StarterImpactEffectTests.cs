using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// ImpactEffect against FakeNatives. Timers are ticked the way the bridge does: before fixedUpdate.
[Collection("BridgeInstances")]
public unsafe class StarterImpactEffectTests : IDisposable
{
  private const string Effect = "effect-1";

  private readonly IDisposable _natives = FakeNatives.Install();
  private readonly LogBindings _originalLog = NativeBindings.Log;

  private static readonly List<(int Level, string Message)> LogCalls = new();

  [UnmanagedCallersOnly]
  private static void RecordLog(int level, IntPtr message)
    => LogCalls.Add((level, Marshal.PtrToStringUTF8(message) ?? ""));

  public StarterImpactEffectTests()
  {
    LogCalls.Clear();
    NativeBindings.Log = new LogBindings { write = &RecordLog };
    FakeNatives.Set("Transform.has", true);
    FakeNatives.SetString("World.spawnEffect", "puff");
  }

  public void Dispose()
  {
    NativeBindings.Log = _originalLog;
    LogCalls.Clear();
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  private static List<string> Warnings() => LogCalls.Where(c => c.Level == 3).Select(c => c.Message).ToList();

  private static void SetField(object script, string name, object value) =>
    script.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(script, value);

  private static void Step(ScriptBase script, float dt)
  {
    script.tickTimers(dt);
    script.fixedUpdate(dt);
  }

  private static List<string> CallsTo(string name) =>
    FakeNatives.Calls.Where(c => c.StartsWith(name + "(", StringComparison.Ordinal)).ToList();

  private static string[] Parts(string call) =>
    call.Substring(call.IndexOf('(') + 1).TrimEnd(')').Split(',');

  private static float[] Numbers(string call, int skip, int count) =>
    Parts(call).Skip(skip).Take(count).Select(a => float.Parse(a, CultureInfo.InvariantCulture)).ToArray();

  private static Vector3 SpawnPosition(string call)
  {
    var n = Numbers(call, 1, 3);
    return new Vector3(n[0], n[1], n[2]);
  }

  private static ImpactEffect NewFloor(float playSeconds = 0f, float cooldown = 1f, float maxPerSecond = 100f,
                                       string effect = Effect)
  {
    var floor = new ImpactEffect { EntityId = "floor" };
    floor.initComponents();
    SetField(floor, "m_effect", effect);
    SetField(floor, "m_playSeconds", playSeconds);
    SetField(floor, "m_bodyCooldown", cooldown);
    SetField(floor, "m_maxPerSecond", maxPerSecond);
    return floor;
  }

  private static void Body(string uuid, Vector3 position, bool rigid = true)
  {
    FakeNatives.Set($"RigidBody.has:{uuid}", rigid);
    FakeNatives.Set($"Transform.getPosition:{uuid}", position);
  }

  [Fact]
  public void SpawnsAtTheRaycastHitWhenTheRayHitsTheFloorItself()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(3f, 2f, 4f));
    FakeNatives.SetString("World.raycast", "floor,1.5,3,0.5,4,0,1,0");

    floor.onCollisionEnter("ball");

    var spawns = CallsTo("World.spawnEffect");
    Assert.Single(spawns);
    Assert.StartsWith("World.spawnEffect(" + Effect + ",", spawns[0]);
    Assert.Equal(new Vector3(3f, 0.5f, 4f), SpawnPosition(spawns[0]));

    var ray = Parts(Assert.Single(CallsTo("World.raycast")));
    Assert.Equal(new Vector3(3f, 2f, 4f), new Vector3(float.Parse(ray[0], CultureInfo.InvariantCulture),
      float.Parse(ray[1], CultureInfo.InvariantCulture), float.Parse(ray[2], CultureInfo.InvariantCulture)));
    Assert.Equal(new Vector3(0f, -1f, 0f), new Vector3(float.Parse(ray[3], CultureInfo.InvariantCulture),
      float.Parse(ray[4], CultureInfo.InvariantCulture), float.Parse(ray[5], CultureInfo.InvariantCulture)));
    Assert.Equal("ball", ray[8]);
  }

  [Fact]
  public void FallsBackToTheBodyPositionWhenTheRayHitsAnotherObjectOrMisses()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(3f, 2f, 4f));
    Body("cube", new Vector3(-1f, 6f, 0f));

    FakeNatives.SetString("World.raycast", "neighbor,1.5,3,0.5,4,0,1,0");
    floor.onCollisionEnter("ball");

    FakeNatives.SetString("World.raycast", null);
    floor.onCollisionEnter("cube");

    var spawns = CallsTo("World.spawnEffect");
    Assert.Equal(2, spawns.Count);
    Assert.Equal(new Vector3(3f, 2f, 4f), SpawnPosition(spawns[0]));
    Assert.Equal(new Vector3(-1f, 6f, 0f), SpawnPosition(spawns[1]));
  }

  [Fact]
  public void IgnoresAnObjectWithoutARigidBody()
  {
    var floor = NewFloor();
    Body("wall", new Vector3(0f, 1f, 0f), rigid: false);
    Body("ball", new Vector3(0f, 1f, 0f));

    floor.onCollisionEnter("wall");
    Assert.Empty(CallsTo("World.spawnEffect"));

    floor.onCollisionEnter("ball");
    Assert.Single(CallsTo("World.spawnEffect"));
  }

  [Fact]
  public void AnEmptyEffectSpawnsNothing()
  {
    var floor = NewFloor(effect: "");
    Body("ball", new Vector3(0f, 1f, 0f));

    floor.onCollisionEnter("ball");
    Assert.Empty(CallsTo("World.spawnEffect"));

    SetField(floor, "m_effect", Effect);
    floor.onCollisionEnter("ball");
    Assert.Single(CallsTo("World.spawnEffect"));
  }

  [Fact]
  public void TheCooldownIsPerBodyAndLapsesAfterTheConfiguredTime()
  {
    var floor = NewFloor(cooldown: 1f);
    Body("ball", new Vector3(0f, 1f, 0f));
    Body("other", new Vector3(5f, 1f, 0f));
    Step(floor, 0.5f);

    floor.onCollisionEnter("ball");
    Assert.Single(CallsTo("World.spawnEffect"));

    Step(floor, 0.5f);
    Step(floor, 0.25f);
    floor.onCollisionEnter("ball");
    Assert.Single(CallsTo("World.spawnEffect"));

    floor.onCollisionEnter("other");
    Assert.Equal(2, CallsTo("World.spawnEffect").Count);

    Step(floor, 0.25f);
    floor.onCollisionEnter("ball");
    Assert.Equal(3, CallsTo("World.spawnEffect").Count);
  }

  [Fact]
  public void TheRateCapLimitsSpawnsAndRefillsOverTime()
  {
    var floor = NewFloor(maxPerSecond: 2f);
    for (var i = 0; i < 5; i++)
    {
      Body($"b{i}", new Vector3(i, 1f, 0f));
    }

    for (var i = 0; i < 5; i++)
    {
      floor.onCollisionEnter($"b{i}");
    }

    Assert.Equal(2, CallsTo("World.spawnEffect").Count);

    Step(floor, 0.5f);
    floor.onCollisionEnter("b2");
    Assert.Equal(3, CallsTo("World.spawnEffect").Count);

    floor.onCollisionEnter("b3");
    Assert.Equal(3, CallsTo("World.spawnEffect").Count);
  }

  [Fact]
  public void PlaySecondsDestroysTheSpawnedEffectAfterThatTimeAndNotBefore()
  {
    var floor = NewFloor(playSeconds: 1f);
    Body("ball", new Vector3(0f, 1f, 0f));

    floor.onCollisionEnter("ball");
    Assert.Single(CallsTo("World.spawnEffect"));
    Assert.Empty(CallsTo("World.destroyObject"));

    Step(floor, 0.5f);
    Assert.Empty(CallsTo("World.destroyObject"));

    Step(floor, 0.5f);
    Assert.Equal(new[] { "World.destroyObject(puff)" }, CallsTo("World.destroyObject"));
  }

  [Fact]
  public void ZeroPlaySecondsNeverDestroysTheEffect()
  {
    var floor = NewFloor(playSeconds: 0f);
    Body("ball", new Vector3(0f, 1f, 0f));

    floor.onCollisionEnter("ball");
    for (var i = 0; i < 10; i++)
    {
      Step(floor, 0.5f);
    }

    Assert.Single(CallsTo("World.spawnEffect"));
    Assert.Empty(CallsTo("World.destroyObject"));
  }

  [Fact]
  public void AFailedSpawnWarnsOnceAndSchedulesNoDestroy()
  {
    FakeNatives.SetString("World.spawnEffect", null);
    var floor = NewFloor(playSeconds: 1f);
    for (var i = 0; i < 3; i++)
    {
      Body($"b{i}", new Vector3(i, 1f, 0f));
      floor.onCollisionEnter($"b{i}");
    }

    Assert.Equal(3, CallsTo("World.spawnEffect").Count);
    var warnings = Warnings();
    Assert.Single(warnings);
    Assert.Contains(Effect, warnings[0]);

    for (var i = 0; i < 4; i++)
    {
      Step(floor, 0.5f);
    }

    Assert.Empty(CallsTo("World.destroyObject"));
  }

  [Fact]
  public void AMaxPerSecondOfZeroTurnsItOff()
  {
    var off = NewFloor(maxPerSecond: 0f);
    Body("ball", new Vector3(0f, 1f, 0f));

    off.onCollisionEnter("ball");
    Step(off, 0.5f);
    off.onCollisionEnter("ball");
    Assert.Empty(CallsTo("World.spawnEffect"));

    var on = NewFloor(maxPerSecond: 1f);
    on.onCollisionEnter("ball");
    Assert.Single(CallsTo("World.spawnEffect"));
  }

  [Fact]
  public void AFractionalRateRefillsOneTokenAfterTwoSeconds()
  {
    var floor = NewFloor(maxPerSecond: 0.5f);
    for (var i = 0; i < 3; i++)
    {
      Body($"b{i}", new Vector3(i, 1f, 0f));
    }

    floor.onCollisionEnter("b0");
    floor.onCollisionEnter("b1");
    Assert.Single(CallsTo("World.spawnEffect"));

    for (var i = 0; i < 3; i++)
    {
      Step(floor, 0.5f);
    }

    floor.onCollisionEnter("b1");
    Assert.Single(CallsTo("World.spawnEffect"));

    Step(floor, 0.5f);
    floor.onCollisionEnter("b1");
    Assert.Equal(2, CallsTo("World.spawnEffect").Count);
  }

  [Fact]
  public void ABodyWithoutATransformSpawnsNothingAndConsumesNoToken()
  {
    var floor = NewFloor(maxPerSecond: 1f);
    FakeNatives.Set("Transform.has", false);
    Body("ghost", new Vector3(0f, 1f, 0f));
    floor.onCollisionEnter("ghost");
    Assert.Empty(CallsTo("World.spawnEffect"));

    FakeNatives.Set("Transform.has", true);
    Body("ball", new Vector3(1f, 1f, 0f));
    floor.onCollisionEnter("ball");
    Assert.Single(CallsTo("World.spawnEffect"));
  }

  [Fact]
  public void ABodyTurnedAwayByAnEmptyBucketGetsNoCooldown()
  {
    var floor = NewFloor(cooldown: 10f, maxPerSecond: 1f);
    Body("first", new Vector3(0f, 1f, 0f));
    Body("second", new Vector3(1f, 1f, 0f));

    floor.onCollisionEnter("first");
    floor.onCollisionEnter("second");
    Assert.Single(CallsTo("World.spawnEffect"));

    Step(floor, 1f);
    floor.onCollisionEnter("second");
    Assert.Equal(2, CallsTo("World.spawnEffect").Count);
  }
}