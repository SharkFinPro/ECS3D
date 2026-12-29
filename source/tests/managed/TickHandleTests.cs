using System;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Which per-tick calls each instance is reported to need, and the handles those calls arrive on.
[Collection("BridgeInstances")]
public sealed class TickHandleTests : IDisposable
{
  private class Idle : ScriptBase
  {
    public void Schedule(float seconds, Action action) => after(seconds, action);

    public TimerHandle Repeat(float seconds, Action action) => every(seconds, action);
  }

  private class Moves : ScriptBase
  {
    public int Fixeds;

    public override void fixedUpdate(float dt) => Fixeds += dt > 0f ? 1 : 0;
  }

  private sealed class MovesThroughItsBase : Moves
  {
  }

  private sealed class Reads : ScriptBase
  {
    public override void variableUpdate()
    {
      // Overriding it is all the bridge looks at.
    }
  }

  private sealed class TimesFromItsConstructor : ScriptBase
  {
    public TimesFromItsConstructor() => after(1f, static () => { });
  }

  private sealed class Throws : ScriptBase
  {
    public int Calls;

    public override void fixedUpdate(float dt)
    {
      Calls++;
      throw new InvalidOperationException($"fixed failed after {dt} s");
    }

    public void Schedule() => after(1f, static () => { });
  }

  private const string Uuid = "tick-uuid";

  private readonly IDisposable _natives;

  public TickHandleTests()
  {
    Bridge.ResetForTests();
    _natives = FakeNatives.Install();
  }

  public void Dispose()
  {
    Bridge.ResetForTests();
    _natives.Dispose();
  }

  private static T Attach<T>() where T : ScriptInstance, new()
  {
    var instance = new T();
    Bridge.AddInstance(Uuid, typeof(T).Name, instance);
    return instance;
  }

  private static int HandleOf<T>() => TickHandles.Of(Bridge.Key(Uuid, typeof(T).Name));

  private static TickNeeds NeedsOf(int handle) => FakeScriptTickNatives.Needs[handle];

  [Fact]
  public void OnlyOverriddenCallbacksAreReported()
  {
    Attach<Idle>();
    Attach<Moves>();
    Attach<MovesThroughItsBase>();
    Attach<Reads>();

    Assert.Equal(TickNeeds.None, NeedsOf(HandleOf<Idle>()));
    Assert.Equal(TickNeeds.FixedUpdate, NeedsOf(HandleOf<Moves>()));
    Assert.Equal(TickNeeds.FixedUpdate, NeedsOf(HandleOf<MovesThroughItsBase>()));
    Assert.Equal(TickNeeds.VariableUpdate, NeedsOf(HandleOf<Reads>()));
  }

  [Fact]
  public void ATimerFromTheConstructorIsReportedOnAttach()
  {
    Attach<TimesFromItsConstructor>();

    Assert.Equal(TickNeeds.FixedUpdate, NeedsOf(HandleOf<TimesFromItsConstructor>()));
  }

  [Fact]
  public void AnIdleInstanceNeedsTicksOnlyWhileItHasATimer()
  {
    var idle = Attach<Idle>();
    var handle = HandleOf<Idle>();
    var fired = 0;

    idle.Schedule(1f, () => fired++);
    Assert.Equal(TickNeeds.FixedUpdate, NeedsOf(handle));

    Bridge.RunFixedUpdate(handle, 0.5f);
    Assert.Equal(0, fired);
    Bridge.RunFixedUpdate(handle, 0.5f);
    Assert.Equal(1, fired);
    Assert.Equal(TickNeeds.None, NeedsOf(handle));

    var repeating = idle.Repeat(1f, static () => { });
    Assert.Equal(TickNeeds.FixedUpdate, NeedsOf(handle));
    repeating.cancel();
    Assert.Equal(TickNeeds.None, NeedsOf(handle));
  }

  [Fact]
  public void ATimerThatSchedulesAnotherKeepsTheInstanceTicking()
  {
    var idle = Attach<Idle>();
    var handle = HandleOf<Idle>();
    idle.Schedule(0f, () => idle.Schedule(5f, static () => { }));

    Bridge.RunFixedUpdate(handle, 0.5f);

    Assert.Equal(TickNeeds.FixedUpdate, NeedsOf(handle));
  }

  [Fact]
  public void AFaultedInstanceNeedsNothingEvenWithANewTimer()
  {
    var script = Attach<Throws>();
    var handle = HandleOf<Throws>();
    Assert.Equal(TickNeeds.FixedUpdate, NeedsOf(handle));

    Bridge.RunFixedUpdate(handle, 0.1f);
    script.Schedule();
    Bridge.RunFixedUpdate(handle, 0.1f);

    Assert.Equal(TickNeeds.None, NeedsOf(handle));
    Assert.Equal(1, script.Calls);
  }

  [Fact]
  public void AStaleHandleReachesNothingAfterDetachAndReattach()
  {
    var first = Attach<Moves>();
    var stale = HandleOf<Moves>();
    Bridge.RemoveInstance(Uuid, nameof(Moves));
    Assert.Equal(TickNeeds.None, NeedsOf(stale));

    var second = Attach<Moves>();
    var fresh = HandleOf<Moves>();
    Bridge.RunFixedUpdate(stale, 0.1f);
    Bridge.RunFixedUpdate(fresh, 0.1f);

    Assert.NotEqual(stale, fresh);
    Assert.Equal((0, 1), (first.Fixeds, second.Fixeds));
  }

  [Fact]
  public void ReplacingAnInstanceUnderItsKeyRetiresTheOldHandle()
  {
    var first = Attach<Moves>();
    var stale = HandleOf<Moves>();
    Attach<Moves>();

    Bridge.RunFixedUpdate(stale, 0.1f);

    Assert.Equal(0, first.Fixeds);
    Assert.Equal(TickNeeds.None, NeedsOf(stale));
  }
}
