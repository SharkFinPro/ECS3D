using System;
using System.Collections.Generic;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Collision and trigger events through Bridge.onCollision, as ScriptEngine calls it.
[Collection("BridgeInstances")]
public sealed unsafe class CollisionDeliveryTests : IDisposable
{
  private const string Uuid = "contact-uuid";

  private class OldForm : ScriptBase
  {
    public readonly List<string> Seen = new();

    public override void onCollisionEnter(string otherUuid) => Seen.Add("enter:" + otherUuid);

    public override void onCollisionStay(string otherUuid) => Seen.Add("stay:" + otherUuid);

    public override void onCollisionExit(string otherUuid) => Seen.Add("exit:" + otherUuid);
  }

  private class NewForm : ScriptBase
  {
    public readonly List<Collision> Seen = new();

    public override void onCollisionEnter(Collision collision) => Seen.Add(collision);

    public override void onCollisionStay(Collision collision) => Seen.Add(collision);
  }

  private sealed class TriggerForm : OldForm
  {
    public override void onTriggerEnter(string otherUuid) => Seen.Add("triggerEnter:" + otherUuid);

    public override void onTriggerStay(string otherUuid) => Seen.Add("triggerStay:" + otherUuid);

    public override void onTriggerExit(string otherUuid) => Seen.Add("triggerExit:" + otherUuid);
  }

  public CollisionDeliveryTests() => Bridge.ResetForTests();

  public void Dispose() => Bridge.ResetForTests();

  private static T Add<T>() where T : ScriptBase, new()
  {
    var script = new T { EntityId = Uuid };
    Bridge.AddInstance(Uuid, typeof(T).Name, script);
    return script;
  }

  private static void Deliver<T>(int eventType, CollisionContactData* contact = null)
  {
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, int, IntPtr, void> onCollision = &Bridge.onCollision;
    var uuid = Marshal.StringToCoTaskMemUTF8(Uuid);
    var name = Marshal.StringToCoTaskMemUTF8(typeof(T).Name);
    var other = Marshal.StringToCoTaskMemUTF8("other");
    onCollision(uuid, name, other, eventType, (IntPtr)contact);
    Marshal.FreeCoTaskMem(uuid);
    Marshal.FreeCoTaskMem(name);
    Marshal.FreeCoTaskMem(other);
  }

  [Fact]
  public void EveryFieldOfTheContactArrivesAndThePointsAreCopied()
  {
    var script = Add<NewForm>();
    var points = stackalloc float[] { 1, 2, 3, 4, 5, 6 };
    var data = new CollisionContactData
    {
      point = new Vector3(7, 8, 9),
      normal = new Vector3(0, 1, 0),
      impulse = new Vector3(10, 11, 12),
      relativeSpeed = 13,
      pointCount = 2,
      points = points
    };

    Deliver<NewForm>(0, &data);
    points[0] = 99;
    Deliver<NewForm>(1);

    var hit = script.Seen[0];
    Assert.Equal("other", hit.otherUuid);
    Assert.True(hit.hasContact);
    Assert.Equal(new[] { new Vector3(1, 2, 3), new Vector3(4, 5, 6) }, hit.points);
    Assert.Equal(new Vector3(7, 8, 9), hit.point);
    Assert.Equal(new Vector3(0, 1, 0), hit.normal);
    Assert.Equal(new Vector3(10, 11, 12), hit.impulse);
    Assert.Equal(13, hit.relativeSpeed);

    var bare = script.Seen[1];
    Assert.False(bare.hasContact);
    Assert.Empty(bare.points);
    Assert.Equal(Vector3.Zero, bare.impulse);
    Assert.Equal(0, bare.relativeSpeed);
  }

  [Fact]
  public void TheContactLayoutMatchesTheNativeStruct()
  {
    CollisionContactData data;
    var start = (byte*)&data;

    Assert.Equal(56, sizeof(CollisionContactData));
    Assert.Equal(0, (byte*)&data.point - start);
    Assert.Equal(12, (byte*)&data.normal - start);
    Assert.Equal(24, (byte*)&data.impulse - start);
    Assert.Equal(36, (byte*)&data.relativeSpeed - start);
    Assert.Equal(40, (byte*)&data.pointCount - start);
    Assert.Equal(48, (byte*)&data.points - start);
  }

  [Fact]
  public void AScriptWithTheOldFormsGetsSolidAndTriggerEventsAlike()
  {
    var script = Add<OldForm>();

    for (var eventType = 0; eventType < 6; eventType++)
    {
      Deliver<OldForm>(eventType);
    }

    Assert.Equal(new[] { "enter:other", "stay:other", "exit:other", "enter:other", "stay:other", "exit:other" },
      script.Seen);
  }

  [Fact]
  public void TheCollisionFormsGetSolidContactsOnly()
  {
    var script = Add<NewForm>();

    Deliver<NewForm>(3);
    Deliver<NewForm>(4);
    Assert.Empty(script.Seen);

    Deliver<NewForm>(0);
    Assert.Single(script.Seen);
  }

  [Fact]
  public void AScriptOverridingTheTriggerFormsGetsTriggersOnlyThere()
  {
    var script = Add<TriggerForm>();

    Deliver<TriggerForm>(3);
    Deliver<TriggerForm>(4);
    Deliver<TriggerForm>(5);

    Assert.Equal(new[] { "triggerEnter:other", "triggerStay:other", "triggerExit:other" }, script.Seen);
  }
}
