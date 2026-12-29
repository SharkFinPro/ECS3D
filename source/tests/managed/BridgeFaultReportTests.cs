using System;
using System.Collections.Concurrent;
using System.Linq;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// What the bridge tells the server when a script throws, through a recording stand-in for the native binding.
[Collection("BridgeInstances")]
public unsafe class BridgeFaultReportTests : IDisposable
{
  private class TimerThrower : ScriptBase
  {
    public void Arm() => every(0.01f, () => throw new InvalidOperationException("timer"));
  }

  [ContinueAfterException]
  private sealed class KeptTimerThrower : TimerThrower { }

  public class ThrowsInConstructor : ScriptBase
  {
    public ThrowsInConstructor() => throw new InvalidOperationException("ctor");
  }

  public sealed class HostileException : Exception
  {
    public override string Message => throw new InvalidOperationException("message is hostile");
  }

  private static readonly ConcurrentQueue<(string Uuid, string ClassName, string Method, string Message)> Reports =
    new();

  private readonly ScriptFaultBindings _previous = Install();
  private readonly string _uuid = Guid.NewGuid().ToString();

  private static ScriptFaultBindings Install()
  {
    var previous = NativeBindings.ScriptFault;
    NativeBindings.ScriptFault = new ScriptFaultBindings { report = &Record };
    return previous;
  }

  public void Dispose()
  {
    NativeBindings.ScriptFault = _previous;
    Bridge.RemoveInstance(_uuid, nameof(ThrowsInConstructor));
    Bridge.RemoveInstance(_uuid, "Thrower");
    Bridge.RemoveInstance(_uuid, "Listener");
    Bridge.RemoveInstance(_uuid, nameof(TimerThrower));
  }

  [UnmanagedCallersOnly]
  private static void Record(IntPtr uuid, IntPtr className, IntPtr method, IntPtr message) =>
    Reports.Enqueue((Marshal.PtrToStringUTF8(uuid)!, Marshal.PtrToStringUTF8(className)!,
                     Marshal.PtrToStringUTF8(method)!, Marshal.PtrToStringUTF8(message)!));

  private (string Uuid, string ClassName, string Method, string Message)[] Mine() =>
    Reports.Where(report => report.Uuid == _uuid).ToArray();

  private bool Throw(Exception ex) => Bridge.RunGuarded(_uuid, "Thrower", "start", () => throw ex);

  [Fact]
  public void AFaultIsReportedOnceWithItsTypeAndMessage()
  {
    Assert.False(Throw(new InvalidOperationException("boom")));
    Assert.False(Throw(new InvalidOperationException("boom")));

    var report = Assert.Single(Mine());
    Assert.Equal("Thrower", report.ClassName);
    Assert.Equal("start", report.Method);
    Assert.Equal("InvalidOperationException: boom", report.Message);
  }

  [Fact]
  public void AThrowingEventHandlerIsReportedOnce()
  {
    var eventName = $"hit-{_uuid}";
    var subscription = Bridge.Events.subscribe(Bridge.Key(_uuid, "Listener"), eventName,
      (Action<object?>)(_ => throw new InvalidOperationException("handler")));
    Assert.True(subscription.isActive);

    Assert.Equal(1, Bridge.Events.publish(eventName, null));
    Assert.Equal(0, Bridge.Events.publish(eventName, null));

    var report = Assert.Single(Mine());
    Assert.Equal("Listener", report.ClassName);
    Assert.Equal($"a handler for event '{eventName}'", report.Method);
  }

  [Fact]
  public void AThrowingTimerIsReportedOnce()
  {
    var script = new TimerThrower();
    Bridge.AddInstance(_uuid, nameof(TimerThrower), script);
    script.Arm();

    Bridge.RunFixedUpdate(_uuid, nameof(TimerThrower), 0.02f);
    Bridge.RunFixedUpdate(_uuid, nameof(TimerThrower), 0.02f);

    Assert.Equal("InvalidOperationException: timer", Assert.Single(Mine()).Message);
  }

  [Fact]
  public void AScriptThatKeepsRunningIsNotReported()
  {
    var script = new KeptTimerThrower();
    Bridge.AddInstance(_uuid, nameof(TimerThrower), script);
    script.Arm();

    Bridge.RunFixedUpdate(_uuid, nameof(TimerThrower), 0.02f);

    Assert.True(Bridge.IsHealthy(_uuid, nameof(TimerThrower)));
    Assert.Empty(Mine());
  }

  [Fact]
  public void AnExceptionThatCannotDescribeItselfIsStillReported()
  {
    Assert.False(Throw(new HostileException()));

    Assert.Equal(nameof(HostileException), Assert.Single(Mine()).Message);
  }

  [Fact]
  public void ARetriedConstructorReportsAgain()
  {
    Assert.False(Bridge.TryCreateInstance(typeof(ThrowsInConstructor), _uuid, nameof(ThrowsInConstructor)));
    Assert.False(Bridge.TryCreateInstance(typeof(ThrowsInConstructor), _uuid, nameof(ThrowsInConstructor)));

    Assert.Equal(2, Mine().Length);
    Assert.All(Mine(), report => Assert.Equal("InvalidOperationException: ctor", report.Message));
  }
}
