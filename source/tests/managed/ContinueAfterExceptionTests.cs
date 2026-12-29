using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// [ContinueAfterException]: which throws leave a script running, and how often they are logged. Every test
// runs a plain script next to an opted-in one as the control.
[Collection("BridgeInstances")]
public sealed unsafe class ContinueAfterExceptionTests : IDisposable
{
  private sealed class BrokenReferenceAttribute : AssetReferenceAttribute
  {
    public BrokenReferenceAttribute() : base("broken")
    {
      throw new InvalidOperationException("broken attribute");
    }
  }

  private class Thrower : ScriptBase
  {
    public int Starts;
    public int Fixeds;
    public int Variables;
    public int Stops;
    public int Collisions;
    public int Invokes;
    public int Timed;
    public int LaterTimed;

    [ExposeToEditor] public int Number = 3;

    public bool ThrowInStart;
    public bool ThrowInUpdates;

    public override void start()
    {
      Starts++;
      if (ThrowInStart)
      {
        throw new InvalidOperationException("start failed");
      }
    }

    public override void fixedUpdate(float dt)
    {
      Fixeds++;
      ThrowIfAsked($"dt {dt}");
    }

    public override void variableUpdate()
    {
      Variables++;
      ThrowIfAsked();
    }

    public override void stop()
    {
      Stops++;
      ThrowIfAsked();
    }

    public override void onCollisionEnter(string otherUuid)
    {
      Collisions++;
      ThrowIfAsked(otherUuid);
    }

    public void Explode()
    {
      Invokes++;
      throw new InvalidOperationException("invoke failed");
    }

    public void AddTimers()
    {
      every(1f, () =>
      {
        Timed++;
        throw new InvalidOperationException("timer failed");
      });
      every(1f, () => LaterTimed++);
    }

    private void ThrowIfAsked(string detail = "")
    {
      if (ThrowInUpdates)
      {
        throw new InvalidOperationException("update failed " + detail);
      }
    }
  }

  [ContinueAfterException]
  private class Kept : Thrower { }

  private sealed class KeptChild : Kept { }

  private class SceneThrower : SceneScript
  {
    public int Events;

    public override void onObjectSpawned(string uuid)
    {
      Events++;
      throw new InvalidOperationException("event failed for " + uuid);
    }
  }

  [ContinueAfterException]
  private sealed class KeptScene : SceneThrower { }

  private class BrokenFields : ScriptBase
  {
    public int Variables;

    [ExposeToEditor, BrokenReference] public string Target = "";

    public override void variableUpdate() => Variables++;
  }

  [ContinueAfterException]
  private sealed class KeptBrokenFields : BrokenFields { }

  [ContinueAfterException]
  private sealed class KeptBrokenConstructor : ScriptBase
  {
    public KeptBrokenConstructor() => throw new InvalidOperationException("constructor failed");
  }

  private sealed class FakeClock : TimeProvider
  {
    private long _milliseconds;

    public override long TimestampFrequency => 1000;

    public override long GetTimestamp() => _milliseconds;

    public void AdvanceTo(long milliseconds) => _milliseconds = milliseconds;
  }

  private const string KeptUuid = "kept-uuid";
  private const string PlainUuid = "plain-uuid";
  private const string Name = "Thrower";

  private static readonly List<string> Errors = new();

  private readonly LogBindings _originalLog = NativeBindings.Log;
  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-continue-" + Guid.NewGuid().ToString("N"));

  public ContinueAfterExceptionTests()
  {
    Bridge.ResetForTests();
    Errors.Clear();
    NativeBindings.Log = new LogBindings { write = &RecordLog };
  }

  public void Dispose()
  {
    NativeBindings.Log = _originalLog;
    Errors.Clear();
    try
    {
      Bridge.ResetForTests();
    }
    finally
    {
      if (Directory.Exists(_dir))
      {
        Directory.Delete(_dir, recursive: true);
      }
    }
  }

  [UnmanagedCallersOnly]
  private static void RecordLog(int level, IntPtr message)
  {
    if (level == 4)
    {
      Errors.Add(Marshal.PtrToStringUTF8(message) ?? "");
    }
  }

  private static (Thrower Kept, Thrower Plain) SeedPair()
  {
    var kept = new Kept();
    var plain = new Thrower();
    Bridge.AddInstance(KeptUuid, Name, kept);
    Bridge.AddInstance(PlainUuid, Name, plain);
    return (kept, plain);
  }

  private static void Call(delegate* unmanaged<IntPtr, IntPtr, void> entry, string uuid)
  {
    using var u = new BridgeEntryPointTests.NativeUtf8(uuid);
    using var c = new BridgeEntryPointTests.NativeUtf8(Name);
    entry(u.Ptr, c.Ptr);
  }

  private static void VariableUpdate(string uuid)
  {
    delegate* unmanaged<int, void> variableUpdate = &Bridge.variableUpdate;
    variableUpdate(TickHandles.Of(Bridge.Key(uuid, Name)));
  }

  private static void AssertOnlyKeptIsHealthy()
  {
    Assert.True(Bridge.IsHealthy(KeptUuid, Name));
    Assert.False(Bridge.IsHealthy(PlainUuid, Name));
  }

  [Fact]
  public void FixedUpdate_KeepsBeingCalledOnlyWhenOptedIn()
  {
    var (kept, plain) = SeedPair();
    kept.ThrowInUpdates = plain.ThrowInUpdates = true;

    for (var i = 0; i < 3; i++)
    {
      Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);
      Bridge.RunFixedUpdate(PlainUuid, Name, 0.1f);
    }

    Assert.Equal((3, 1), (kept.Fixeds, plain.Fixeds));
    AssertOnlyKeptIsHealthy();
    Assert.Contains("keeps running", Errors[0]);
    Assert.Contains("update failed", Errors[0]);
    Assert.Contains("has been stopped", Errors[1]);
  }

  [Fact]
  public void VariableUpdate_KeepsBeingCalledOnlyWhenOptedIn()
  {
    var (kept, plain) = SeedPair();
    kept.ThrowInUpdates = plain.ThrowInUpdates = true;

    for (var i = 0; i < 2; i++)
    {
      VariableUpdate(KeptUuid);
      VariableUpdate(PlainUuid);
    }

    Assert.Equal((2, 1), (kept.Variables, plain.Variables));
    AssertOnlyKeptIsHealthy();
  }

  [Fact]
  public void Start_ThrowingLeavesAnOptedInScriptTicking()
  {
    var (kept, plain) = SeedPair();
    kept.ThrowInStart = plain.ThrowInStart = true;

    Call(&Bridge.start, KeptUuid);
    Call(&Bridge.start, PlainUuid);
    VariableUpdate(KeptUuid);
    VariableUpdate(PlainUuid);

    Assert.Equal((1, 1), (kept.Starts, kept.Variables));
    Assert.Equal((1, 0), (plain.Starts, plain.Variables));
    AssertOnlyKeptIsHealthy();
  }

  [Fact]
  public void Stop_ThrowingDoesNotFaultAnOptedInScript()
  {
    var (kept, plain) = SeedPair();
    kept.ThrowInUpdates = plain.ThrowInUpdates = true;

    Call(&Bridge.stop, KeptUuid);
    Call(&Bridge.stop, PlainUuid);

    Assert.Equal((1, 1), (kept.Stops, plain.Stops));
    AssertOnlyKeptIsHealthy();
  }

  [Fact]
  public void Collisions_KeepBeingDeliveredOnlyWhenOptedIn()
  {
    var (kept, plain) = SeedPair();
    kept.ThrowInUpdates = plain.ThrowInUpdates = true;

    for (var i = 0; i < 2; i++)
    {
      Bridge.DeliverCollision(KeptUuid, Name, "other", 0);
      Bridge.DeliverCollision(PlainUuid, Name, "other", 0);
    }

    Assert.Equal((2, 1), (kept.Collisions, plain.Collisions));
  }

  [Fact]
  public void SceneEvents_KeepBeingDeliveredOnlyWhenOptedIn()
  {
    var kept = new KeptScene();
    var plain = new SceneThrower();
    Bridge.AddInstance(KeptUuid, Name, kept);
    Bridge.AddInstance(PlainUuid, Name, plain);

    for (var i = 0; i < 2; i++)
    {
      Bridge.DeliverSceneEvent(KeptUuid, Name, 2, "spawned", 0);
      Bridge.DeliverSceneEvent(PlainUuid, Name, 2, "spawned", 0);
    }

    Assert.Equal((2, 1), (kept.Events, plain.Events));
    AssertOnlyKeptIsHealthy();
  }

  [Fact]
  public void EventHandlers_KeepBeingCalledOnlyWhenOptedIn()
  {
    SeedPair();
    var kept = 0;
    var plain = 0;
    Bridge.Events.subscribe(Bridge.Key(KeptUuid, Name), "ping", _ =>
    {
      kept++;
      throw new InvalidOperationException("handler failed");
    });
    Bridge.Events.subscribe(Bridge.Key(PlainUuid, Name), "ping", _ =>
    {
      plain++;
      throw new InvalidOperationException("handler failed");
    });

    Bridge.Events.publish("ping", null);
    Bridge.Events.publish("ping", null);

    Assert.Equal((2, 1), (kept, plain));
    AssertOnlyKeptIsHealthy();
  }

  [Fact]
  public void FieldGetter_ThrowingFaultsEvenAnOptedInScript()
  {
    var (kept, _) = SeedPair();
    VariableUpdate(KeptUuid);
    Assert.Equal(1, kept.Variables);
    Assert.True(Bridge.IsHealthy(KeptUuid, Name));

    ReadNumberAsFloat(KeptUuid);
    ReadNumberAsFloat(PlainUuid);

    Assert.False(Bridge.IsHealthy(KeptUuid, Name));
    Assert.False(Bridge.IsHealthy(PlainUuid, Name));
    Assert.Equal(2, Errors.Count);
    Assert.All(Errors, error => Assert.Contains("has been stopped", error));
  }

  // Reading an int field as a float throws.
  private static void ReadNumberAsFloat(string uuid)
  {
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float> getFloat = &Bridge.getFieldFloat;
    using var u = new BridgeEntryPointTests.NativeUtf8(uuid);
    using var c = new BridgeEntryPointTests.NativeUtf8(Name);
    using var number = new BridgeEntryPointTests.NativeUtf8("Number");
    Assert.Equal(0f, getFloat(u.Ptr, c.Ptr, number.Ptr));
  }

  [Fact]
  public void Stop_ThrowingOnAFaultedScriptDoesNotReportThatItKeepsRunning()
  {
    var (kept, _) = SeedPair();
    kept.ThrowInUpdates = true;
    Call(&Bridge.stop, KeptUuid);
    Assert.Contains("keeps running", Assert.Single(Errors));

    ReadNumberAsFloat(KeptUuid);
    Errors.Clear();
    Call(&Bridge.stop, KeptUuid);

    Assert.Equal(2, kept.Stops);
    var error = Assert.Single(Errors);
    Assert.Contains("has been stopped", error);
    Assert.DoesNotContain("keeps running", error);
  }

  [Fact]
  public void GetExposedFields_ThrowingFaultsEvenAnOptedInScript()
  {
    var kept = new KeptBrokenFields();
    var plain = new BrokenFields();
    Bridge.AddInstance(KeptUuid, Name, kept);
    Bridge.AddInstance(PlainUuid, Name, plain);
    delegate* unmanaged<IntPtr, IntPtr, IntPtr> getExposedFields = &Bridge.getExposedFields;
    delegate* unmanaged<IntPtr, void> freeString = &Bridge.freeString;
    VariableUpdate(KeptUuid);
    Assert.Equal(1, kept.Variables);

    foreach (var uuid in new[] { KeptUuid, PlainUuid })
    {
      using var u = new BridgeEntryPointTests.NativeUtf8(uuid);
      using var c = new BridgeEntryPointTests.NativeUtf8(Name);
      var result = getExposedFields(u.Ptr, c.Ptr);
      Assert.Equal("[]", Marshal.PtrToStringUTF8(result));
      freeString(result);
    }

    Assert.False(Bridge.IsHealthy(KeptUuid, Name));
    Assert.False(Bridge.IsHealthy(PlainUuid, Name));
    Assert.Equal(2, Errors.Count);
    Assert.All(Errors, error => Assert.Contains("has been stopped", error));
  }

  [Fact]
  public void TryInvoke_KeepsReachingTheMethodOnlyWhenOptedIn()
  {
    var (kept, plain) = SeedPair();
    Assert.True(Bridge.TryFindScript(KeptUuid, Name, out ScriptHandle keptHandle));
    Assert.True(Bridge.TryFindScript(PlainUuid, Name, out ScriptHandle plainHandle));

    for (var i = 0; i < 2; i++)
    {
      Assert.False(keptHandle.tryInvoke("Explode"));
      Assert.False(plainHandle.tryInvoke("Explode"));
    }

    Assert.Equal((2, 1), (kept.Invokes, plain.Invokes));
    Assert.True(keptHandle.isAlive);
    Assert.False(plainHandle.isAlive);
    Assert.Contains("invoke failed", Errors[0]);
  }

  [Fact]
  public void Timers_DropOnlyTheFailedCallWhenOptedIn()
  {
    var (kept, plain) = SeedPair();
    kept.AddTimers();
    plain.AddTimers();

    for (var i = 0; i < 2; i++)
    {
      Bridge.RunFixedUpdate(KeptUuid, Name, 1f);
      Bridge.RunFixedUpdate(PlainUuid, Name, 1f);
    }

    // The repeating timer that throws keeps repeating, and the rest of each tick still runs.
    Assert.Equal((2, 2, 2), (kept.Timed, kept.LaterTimed, kept.Fixeds));
    Assert.Equal((1, 0, 0), (plain.Timed, plain.LaterTimed, plain.Fixeds));
    AssertOnlyKeptIsHealthy();
    Assert.Contains("a timer callback", Errors[0]);
  }

  [Fact]
  public void Constructor_ThrowingStillCannotAttachAnOptedInScript()
  {
    Assert.False(Bridge.TryCreateInstance(typeof(KeptBrokenConstructor), KeptUuid, Name));

    Assert.False(Bridge.IsHealthy(KeptUuid, Name));
    Assert.False(Bridge.RunGuarded(KeptUuid, Name, "test", () => { }));
    Assert.Contains("has been stopped", Assert.Single(Errors));
  }

  [Fact]
  public void TheAttributeIsInherited()
  {
    var child = new KeptChild { ThrowInUpdates = true };
    Bridge.AddInstance(KeptUuid, Name, child);

    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);
    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);

    Assert.Equal(2, child.Fixeds);
    Assert.True(Bridge.IsHealthy(KeptUuid, Name));
  }

  [Fact]
  public void Reports_AreOneEveryFiveSecondsPerInstanceAndMethodAndCountTheDropped()
  {
    var clock = new FakeClock();
    Bridge.Continuation.Clock = clock;
    var (kept, _) = SeedPair();
    kept.ThrowInUpdates = true;

    foreach (var time in new long[] { 0, 1000, 2000, 4999 })
    {
      clock.AdvanceTo(time);
      Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);
    }

    Assert.DoesNotContain("were dropped", Assert.Single(Errors));

    clock.AdvanceTo(5000);
    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);

    Assert.Equal(2, Errors.Count);
    Assert.Contains("3 more from fixedUpdate were dropped", Errors[1]);

    // The count starts again, and another method or instance reports at once.
    clock.AdvanceTo(9999);
    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);
    Assert.Equal(2, Errors.Count);
    VariableUpdate(KeptUuid);
    Assert.Equal(3, Errors.Count);

    var other = new Kept { ThrowInUpdates = true };
    Bridge.AddInstance("other-uuid", Name, other);
    Bridge.RunFixedUpdate("other-uuid", Name, 0.1f);
    Assert.Equal(4, Errors.Count);

    clock.AdvanceTo(10000);
    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);
    Assert.Contains("1 more from fixedUpdate were dropped", Errors[4]);
  }

  [Fact]
  public void Reports_ShareOneLimitAcrossEventNames()
  {
    var clock = new FakeClock();
    Bridge.Continuation.Clock = clock;
    SeedPair();
    foreach (var eventName in new[] { "first", "second" })
    {
      Bridge.Events.subscribe(Bridge.Key(KeptUuid, Name), eventName,
                              _ => throw new InvalidOperationException("handler failed"));
    }

    Bridge.Events.publish("first", null);
    Bridge.Events.publish("second", null);

    Assert.Contains("event 'first'", Assert.Single(Errors));

    clock.AdvanceTo(5000);
    Bridge.Events.publish("second", null);

    Assert.Equal(2, Errors.Count);
    Assert.Contains("event 'second'", Errors[1]);
    Assert.Contains("1 more from event handlers were dropped", Errors[1]);
  }

  [Fact]
  public void Reports_StartOverForAReattachedScript()
  {
    Bridge.Continuation.Clock = new FakeClock();
    Bridge.AddInstance(KeptUuid, Name, new Kept { ThrowInUpdates = true });
    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);
    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);
    Assert.Single(Errors);

    Bridge.RemoveInstance(KeptUuid, Name);
    Bridge.AddInstance(KeptUuid, Name, new Kept { ThrowInUpdates = true });
    Bridge.RunFixedUpdate(KeptUuid, Name, 0.1f);

    Assert.Equal(2, Errors.Count);
    Assert.DoesNotContain("were dropped", Errors[1]);
  }

  [Fact]
  public void CompiledScripts_CanOptInAndAReloadStartsOver()
  {
    const string Source = """
                          using System;
                          using ScriptBridge;
                          [ContinueAfterException]
                          public class Keeps : ScriptBase
                          {
                              public override void fixedUpdate(float dt) => throw new InvalidOperationException("kept");
                          }
                          public class Stops : ScriptBase
                          {
                              public override void fixedUpdate(float dt) => throw new InvalidOperationException("stops");
                          }
                          """;
    Directory.CreateDirectory(_dir);
    File.WriteAllText(Path.Combine(_dir, "scripts.cs"), Source);
    Bridge.Initialize(_dir);
    Bridge.Continuation.Clock = new FakeClock();

    AttachAndTickTwice("Keeps");
    AttachAndTickTwice("Stops");

    Assert.True(Bridge.IsHealthy(KeptUuid, "Keeps"));
    Assert.False(Bridge.IsHealthy(KeptUuid, "Stops"));
    Assert.Equal(2, Errors.Count);

    Assert.True(Bridge.Reload());
    AttachAndTickTwice("Keeps");

    Assert.True(Bridge.IsHealthy(KeptUuid, "Keeps"));
    Assert.Equal(3, Errors.Count);
    Assert.DoesNotContain("were dropped", Errors.Last());
  }

  private static void AttachAndTickTwice(string className)
  {
    var type = Bridge.LoadedScriptAssembly!.GetType(className);
    Assert.True(Bridge.TryCreateInstance(type, KeptUuid, className));
    Bridge.RunFixedUpdate(KeptUuid, className, 0.1f);
    Bridge.RunFixedUpdate(KeptUuid, className, 0.1f);
  }
}
