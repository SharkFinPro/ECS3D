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

// ContactEffect against FakeNatives. Timers are ticked the way the bridge does: before fixedUpdate. The fake velocity
// is one value for every body.
[Collection("BridgeInstances")]
public unsafe class StarterContactEffectTests : IDisposable
{
  private const string Effect = "effect-1";

  private readonly IDisposable _natives = FakeNatives.Install();
  private readonly LogBindings _originalLog = NativeBindings.Log;

  private static readonly List<(int Level, string Message)> LogCalls = new();

  [UnmanagedCallersOnly]
  private static void RecordLog(int level, IntPtr message)
    => LogCalls.Add((level, Marshal.PtrToStringUTF8(message) ?? ""));

  public StarterContactEffectTests()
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

  private static int Spawns() => CallsTo("World.spawnEffect").Count;

  private static string[] Parts(string call) =>
    call.Substring(call.IndexOf('(') + 1).TrimEnd(')').Split(',');

  private static Vector3 VectorAt(string call, int skip)
  {
    var n = Parts(call).Skip(skip).Take(3).Select(a => float.Parse(a, CultureInfo.InvariantCulture)).ToArray();
    return new Vector3(n[0], n[1], n[2]);
  }

  private static ContactEffect NewFloor()
  {
    var floor = new ContactEffect { EntityId = "floor" };
    floor.initComponents();
    SetField(floor, "m_effect", Effect);
    return floor;
  }

  // Solid contact events with nothing measured, unless a point is given.
  private static Collision Touch(string uuid, Vector3? point = null) =>
    point is Vector3 at ? new Collision(uuid, new[] { at }, at) : new Collision(uuid);

  private static void Enter(ContactEffect floor, string uuid) => floor.onCollisionEnter(Touch(uuid));

  private static void Body(string uuid, Vector3 position)
  {
    FakeNatives.Set($"RigidBody.has:{uuid}", true);
    FakeNatives.Set($"Transform.getPosition:{uuid}", position);
  }

  private static void Speed(float metersPerSecond) =>
    FakeNatives.Set("RigidBody.getVelocity", new Vector3(metersPerSecond, 0f, 0f));

  // Ticks the floor and reports one tick of a body staying in contact.
  private static void StayTicks(ContactEffect floor, string uuid, int ticks, float dt)
  {
    for (var i = 0; i < ticks; i++)
    {
      Step(floor, dt);
      floor.onCollisionStay(Touch(uuid));
    }
  }

  [Fact]
  public void FirstContactSpawnsAtTheHostHitPoint()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(3f, 2f, 4f));
    FakeNatives.SetString("World.raycast", "floor,1.5,3,0.5,4,0,1,0");

    floor.onTriggerEnter("ball");

    var spawn = Assert.Single(CallsTo("World.spawnEffect"));
    Assert.StartsWith("World.spawnEffect(" + Effect + ",", spawn);
    Assert.Equal(new Vector3(3f, 0.5f, 4f), VectorAt(spawn, 1));

    var ray = Parts(Assert.Single(CallsTo("World.raycast")));
    Assert.Equal(new Vector3(3f, 2f, 4f), VectorAt(CallsTo("World.raycast")[0], 0));
    Assert.Equal(new Vector3(0f, -1f, 0f), VectorAt(CallsTo("World.raycast")[0], 3));
    Assert.Equal("ball", ray[8]);
  }

  [Fact]
  public void AContactPointIsUsedForLandingAndTrailWithoutARay()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 0.5f);
    Body("ball", new Vector3(3f, 2f, 4f));
    FakeNatives.SetString("World.raycast", "floor,1.5,3,0.5,4,0,1,0");
    Speed(4f);

    floor.onCollisionEnter(Touch("ball", new Vector3(1f, 0f, 2f)));
    Step(floor, 0.125f);
    floor.onCollisionStay(Touch("ball", new Vector3(2f, 0f, 2f)));

    var spawns = CallsTo("World.spawnEffect");
    Assert.Equal(2, spawns.Count);
    Assert.Equal(new Vector3(1f, 0f, 2f), VectorAt(spawns[0], 1));
    Assert.Equal(new Vector3(2f, 0f, 2f), VectorAt(spawns[1], 1));
    Assert.Empty(CallsTo("World.raycast"));
  }

  [Fact]
  public void ATriggerHostRaisesTheLandingAndTheTrail()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 0.5f);
    Body("ball", new Vector3(3f, 2f, 4f));
    Speed(4f);

    floor.onTriggerEnter("ball");
    Step(floor, 0.125f);
    floor.onTriggerStay("ball");

    Assert.Equal(2, Spawns());
  }

  private sealed class ListeningFloor : ContactEffect
  {
    public readonly List<string> Heard = new();

    public override void onCollisionEnter(string otherUuid) => Heard.Add("enter:" + otherUuid);

    public override void onCollisionStay(string otherUuid) => Heard.Add("stay:" + otherUuid);
  }

  [Fact]
  public void ASubclassWithTheStringFormsStillHearsSolidAndTriggerContactsOnce()
  {
    var floor = new ListeningFloor { EntityId = "floor" };
    floor.initComponents();
    typeof(ContactEffect).GetField("m_effect", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(floor, Effect);
    Body("ball", new Vector3(3f, 2f, 4f));
    Body("cube", new Vector3(1f, 2f, 0f));

    Enter(floor, "ball");
    floor.onCollisionStay(Touch("ball"));
    floor.onTriggerEnter("cube");
    floor.onTriggerStay("cube");

    Assert.Equal(new[] { "enter:ball", "stay:ball", "enter:cube", "stay:cube" }, floor.Heard);
    Assert.Equal(2, Spawns());
  }

  [Fact]
  public void FallsBackToTheBodyPositionWhenTheRayHitsAnotherObjectOrMisses()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(3f, 2f, 4f));
    Body("cube", new Vector3(-1f, 6f, 0f));

    FakeNatives.SetString("World.raycast", "neighbor,1.5,3,0.5,4,0,1,0");
    Enter(floor, "ball");

    FakeNatives.SetString("World.raycast", null);
    Enter(floor, "cube");

    var spawns = CallsTo("World.spawnEffect");
    Assert.Equal(2, spawns.Count);
    Assert.Equal(new Vector3(3f, 2f, 4f), VectorAt(spawns[0], 1));
    Assert.Equal(new Vector3(-1f, 6f, 0f), VectorAt(spawns[1], 1));
  }

  [Fact]
  public void TriggersAreAskedForOnlyWhenTheSolidRayMissesTheHost()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(3f, 2f, 4f));
    FakeNatives.SetString("World.raycast", null);

    floor.onTriggerEnter("ball");

    Assert.Equal(new[] { "0", "1" }, CallsTo("World.raycast").Select(call => Parts(call)[9]));
  }

  [Fact]
  public void ABodyThatLeavesAndReturnsWithinLandingAfterRaisesNoSecondLanding()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(0f, 1f, 0f));

    Enter(floor, "ball");
    Assert.Equal(1, Spawns());

    Step(floor, 0.125f);
    floor.onCollisionExit("ball");
    Enter(floor, "ball");
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void ABodyThatLeavesForLongerThanLandingAfterLandsAgain()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(0f, 1f, 0f));

    Enter(floor, "ball");
    Step(floor, 0.125f);
    floor.onCollisionExit("ball");
    Step(floor, 0.5f);
    Enter(floor, "ball");

    Assert.Equal(2, Spawns());
  }

  [Fact]
  public void StayingInContactKeepsTheBodyFromLandingAgain()
  {
    var floor = NewFloor();
    Body("ball", new Vector3(0f, 1f, 0f));

    Enter(floor, "ball");
    StayTicks(floor, "ball", 8, 0.125f);
    floor.onCollisionExit("ball");
    Enter(floor, "ball");

    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void AMovingBodyLeavesOneEffectPerTrailSpacing()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 1f);
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(4f);

    StayTicks(floor, "ball", 8, 0.125f);

    Assert.Equal(4, Spawns());
  }

  [Fact]
  public void BelowMinTrailSpeedLeavesNoTrailAndDoesNotAccumulateDistance()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 1f);
    Body("ball", new Vector3(0f, 1f, 0f));

    Speed(0.5f);
    StayTicks(floor, "ball", 20, 0.125f);
    Assert.Equal(0, Spawns());

    Speed(4f);
    StayTicks(floor, "ball", 1, 0.125f);
    Assert.Equal(0, Spawns());

    StayTicks(floor, "ball", 1, 0.125f);
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void ATrailSpacingOfZeroTurnsTrailsOffButLandingsStillFire()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 0f);
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(4f);

    Enter(floor, "ball");
    StayTicks(floor, "ball", 8, 0.125f);
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void AWaitingTrailFiresAsSoonAsATokenIsBack()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 1f);
    SetField(floor, "m_maxPerSecond", 1f);
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(8f);

    StayTicks(floor, "ball", 8, 0.125f);
    Assert.Equal(1, Spawns());

    StayTicks(floor, "ball", 1, 0.125f);
    Assert.Equal(2, Spawns());
  }

  [Fact]
  public void APlayerRaisesNeitherALandingNorATrail()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 1f);
    Body("player", new Vector3(0f, 1f, 0f));
    Body("ball", new Vector3(5f, 1f, 0f));
    FakeNatives.Set("PlayerController.has:player", true);
    Speed(4f);

    Enter(floor, "player");
    StayTicks(floor, "player", 8, 0.125f);
    floor.onCollisionExit("player");
    Assert.Equal(0, Spawns());

    Enter(floor, "ball");
    StayTicks(floor, "ball", 8, 0.125f);
    Assert.Equal(5, Spawns());
  }

  [Fact]
  public void IgnoresAnObjectWithoutARigidBody()
  {
    var floor = NewFloor();
    Body("wall", new Vector3(0f, 1f, 0f));
    FakeNatives.Set("RigidBody.has:wall", false);
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(4f);

    Enter(floor, "wall");
    StayTicks(floor, "wall", 8, 0.125f);
    Assert.Equal(0, Spawns());

    Enter(floor, "ball");
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void AnEmptyEffectSpawnsNothing()
  {
    var floor = NewFloor();
    SetField(floor, "m_effect", "");
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(4f);

    Enter(floor, "ball");
    StayTicks(floor, "ball", 8, 0.125f);
    Assert.Equal(0, Spawns());

    SetField(floor, "m_effect", Effect);
    floor.onCollisionExit("ball");
    Step(floor, 0.5f);
    Enter(floor, "ball");
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void TheRateCapLimitsSpawnsAndRefillsOverTime()
  {
    var floor = NewFloor();
    SetField(floor, "m_maxPerSecond", 2f);
    for (var i = 0; i < 7; i++)
    {
      Body($"b{i}", new Vector3(i, 1f, 0f));
    }

    for (var i = 0; i < 5; i++)
    {
      Enter(floor, $"b{i}");
    }

    Assert.Equal(2, Spawns());

    Step(floor, 0.5f);
    Enter(floor, "b5");
    Assert.Equal(3, Spawns());

    Enter(floor, "b6");
    Assert.Equal(3, Spawns());
  }

  [Fact]
  public void AMaxPerSecondOfZeroTurnsItOff()
  {
    var off = NewFloor();
    SetField(off, "m_maxPerSecond", 0f);
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(4f);

    Enter(off, "ball");
    StayTicks(off, "ball", 8, 0.125f);
    Assert.Equal(0, Spawns());

    var on = NewFloor();
    SetField(on, "m_maxPerSecond", 1f);
    Enter(on, "ball");
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void ABodyWithoutATransformSpawnsNothingAndConsumesNoToken()
  {
    var floor = NewFloor();
    SetField(floor, "m_maxPerSecond", 1f);
    FakeNatives.Set("Transform.has", false);
    Body("ghost", new Vector3(0f, 1f, 0f));
    Enter(floor, "ghost");
    Assert.Equal(0, Spawns());

    FakeNatives.Set("Transform.has", true);
    Body("ball", new Vector3(1f, 1f, 0f));
    Enter(floor, "ball");
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void DestroyAfterDestroysTheSpawnedEffectAfterThatTimeAndNotBefore()
  {
    var floor = NewFloor();
    SetField(floor, "m_destroyAfter", 1f);
    Body("ball", new Vector3(0f, 1f, 0f));

    Enter(floor, "ball");
    Assert.Equal(1, Spawns());
    Assert.Empty(CallsTo("World.destroyObject"));

    Step(floor, 0.5f);
    Assert.Empty(CallsTo("World.destroyObject"));

    Step(floor, 0.5f);
    Assert.Equal(new[] { "World.destroyObject(puff,0)" }, CallsTo("World.destroyObject"));
  }

  [Fact]
  public void ADestroyAfterOfZeroNeverDestroysTheEffect()
  {
    var floor = NewFloor();
    SetField(floor, "m_destroyAfter", 0f);
    Body("ball", new Vector3(0f, 1f, 0f));

    Enter(floor, "ball");
    for (var i = 0; i < 20; i++)
    {
      Step(floor, 0.5f);
    }

    Assert.Equal(1, Spawns());
    Assert.Empty(CallsTo("World.destroyObject"));
  }

  [Fact]
  public void AFailedSpawnWarnsOnceAndSchedulesNoDestroy()
  {
    FakeNatives.SetString("World.spawnEffect", null);
    var floor = NewFloor();
    for (var i = 0; i < 3; i++)
    {
      Body($"b{i}", new Vector3(i, 1f, 0f));
      Enter(floor, $"b{i}");
    }

    Assert.Equal(3, Spawns());
    var warnings = Warnings();
    Assert.Single(warnings);
    Assert.Contains(Effect, warnings[0]);

    for (var i = 0; i < 8; i++)
    {
      Step(floor, 0.5f);
    }

    Assert.Empty(CallsTo("World.destroyObject"));
  }

  [Fact]
  public void ARecordUntouchedForMoreThanFiveSecondsIsForgotten()
  {
    var floor = NewFloor();
    SetField(floor, "m_landingAfter", 1000f);
    Body("ball", new Vector3(0f, 1f, 0f));

    Enter(floor, "ball");
    floor.onCollisionExit("ball");
    Enter(floor, "ball");
    Assert.Equal(1, Spawns());

    for (var i = 0; i < 14; i++)
    {
      Step(floor, 0.5f);
    }

    Enter(floor, "ball");
    Assert.Equal(2, Spawns());
  }

  [Fact]
  public void ARecordKeptAliveByStaysSurvivesThePruning()
  {
    var floor = NewFloor();
    SetField(floor, "m_landingAfter", 1000f);
    Body("ball", new Vector3(0f, 1f, 0f));

    Enter(floor, "ball");
    StayTicks(floor, "ball", 20, 0.5f);
    Enter(floor, "ball");

    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void AStayBeforeAnyEnterStartsATrailWithoutALanding()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 1f);
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(4f);

    StayTicks(floor, "ball", 1, 0.125f);
    Assert.Equal(0, Spawns());

    StayTicks(floor, "ball", 1, 0.125f);
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void TrailDistanceAccumulatesWithTheDtOfTheLastFixedUpdate()
  {
    var floor = NewFloor();
    SetField(floor, "m_trailSpacing", 1f);
    Body("ball", new Vector3(0f, 1f, 0f));
    Speed(4f);

    StayTicks(floor, "ball", 1, 0.0625f);
    Assert.Equal(0, Spawns());

    StayTicks(floor, "ball", 1, 0.5f);
    Assert.Equal(1, Spawns());
  }

  [Fact]
  public void TheBodyOfARecordIsResolvedOnceNotOnEveryStay()
  {
    var floor = NewFloor();
    Body("player", new Vector3(0f, 1f, 0f));
    Body("ball", new Vector3(5f, 1f, 0f));
    FakeNatives.Set("PlayerController.has:player", true);

    StayTicks(floor, "player", 8, 0.125f);
    StayTicks(floor, "ball", 8, 0.125f);

    Assert.Equal(new[] { "PlayerController.has(player)", "PlayerController.has(ball)" },
      CallsTo("PlayerController.has"));
    Assert.Equal(new[] { "RigidBody.has(player)", "RigidBody.has(ball)" }, CallsTo("RigidBody.has"));
  }

  [Fact]
  public void ABadEffectWarnsAgainAfterAGoodSpawn()
  {
    var floor = NewFloor();
    for (var i = 0; i < 3; i++)
    {
      Body($"b{i}", new Vector3(i, 1f, 0f));
    }

    FakeNatives.SetString("World.spawnEffect", null);
    Enter(floor, "b0");
    Assert.Single(Warnings());

    FakeNatives.SetString("World.spawnEffect", "puff");
    Enter(floor, "b1");
    Assert.Single(Warnings());

    FakeNatives.SetString("World.spawnEffect", null);
    Enter(floor, "b2");
    Assert.Equal(2, Warnings().Count);
  }
}