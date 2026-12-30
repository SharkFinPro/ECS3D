using System;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// LaserPointer, Orbiter and PingPongMover on parented objects. The "frame" object sits at (10, 0, 0), turned 90
// degrees about Y and scaled by 2, so its local +X is world -Z, twice as long.
[Collection("BridgeInstances")]
public class StarterUnderAParentTests : StarterWorldFixture
{
  public StarterUnderAParentTests()
  {
    _world.UseParents();
    _world.Add("frame", "Frame", new Vector3(10f, 0f, 0f));
    _world.Turn("frame", new Vector3(0f, 90f, 0f));
    _world.Resize("frame", new Vector3(2f, 2f, 2f));
  }

  private static T Make<T>(params (string Field, object Value)[] fields) where T : ScriptBase, new()
  {
    var script = new T { EntityId = "me" };
    script.initComponents();
    foreach (var (field, value) in fields)
    {
      SetField(script, field, value);
    }

    script.start();
    return script;
  }

  private static void Tick(ScriptBase script, float dt)
  {
    script.tickTimers(dt);
    script.fixedUpdate(dt);
  }

  private void AssertFacing(Vector3 forward, Quaternion orientation)
  {
    AssertVec(forward, Vector3.Transform(-Vector3.UnitZ, orientation));
    AssertVec(Vector3.UnitY, Vector3.Transform(Vector3.UnitY, orientation));
  }

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void LaserPointer_PutsTheMarkerOnTheHitPoint(bool parented)
  {
    _world.Add("me", "Me", Vector3.Zero);
    _world.Add("mk", "Marker", Vector3.Zero);
    if (parented)
    {
      _world.Attach("mk", "frame");
    }

    _world.RaycastAnswer = "target,5,4,1,-2,0,0,1";
    var laser = Make<LaserPointer>(("m_marker", "Marker"), ("m_logChanges", false));

    Tick(laser, 0.1f);

    AssertVec(new Vector3(4f, 1f, -2f), _world.WorldPositionOf("mk"));
  }

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void Orbiter_OrbitsANamedObjectInTheWorld(bool parented)
  {
    _world.Add("me", "Me", Vector3.Zero);
    _world.Add("planet", "Planet", new Vector3(20f, 0f, 0f));
    if (parented)
    {
      _world.Attach("me", "frame");
    }

    var orbiter = Make<Orbiter>(("m_centerObject", "Planet"), ("m_periodSeconds", 8.0f), ("m_faceTravel", true));

    Tick(orbiter, 0.0f);
    AssertVec(new Vector3(25f, 0f, 0f), _world.WorldPositionOf("me"));
    AssertFacing(-Vector3.UnitZ, _world.OrientationOf("me"));

    Tick(orbiter, 2.0f);
    AssertVec(new Vector3(20f, 0f, -5f), _world.WorldPositionOf("me"));
    AssertFacing(-Vector3.UnitX, _world.OrientationOf("me"));
    Assert.Empty(_world.Warnings);
  }

  [Fact]
  public void Orbiter_OrbitsTheFixedCenterInTheParentsFrame()
  {
    _world.Add("me", "Me", Vector3.Zero);
    _world.Attach("me", "frame");
    var orbiter = Make<Orbiter>(("m_center", new Vector3(1f, 0f, 0f)), ("m_faceTravel", true));

    Tick(orbiter, 0.0f);

    AssertVec(new Vector3(6f, 0f, 0f), _world.PositionOf("me"));
    AssertFacing(-Vector3.UnitZ, StarterUtils.eulerToQuaternion(_world.RotationOf("me")));
    AssertVec(new Vector3(10f, 0f, -12f), _world.WorldPositionOf("me"));
    Assert.Empty(_world.Warnings);
  }

  // A platform under the frame at its origin, moving along its local +X: 1 world unit along -Z per tick.
  private PingPongMover Platform()
  {
    _world.Add("me", "Me", Vector3.Zero);
    _world.Attach("me", "frame");
    return Make<PingPongMover>(("m_offset", new Vector3(4f, 0f, 0f)), ("m_ease", false));
  }

  private void Body(string uuid, Vector3 position)
  {
    _world.Add(uuid, uuid, position);
    _world.GiveBody(uuid);
  }

  private void Child(string uuid, string parent, Vector3 local)
  {
    Body(uuid, local);
    _world.Attach(uuid, parent);
  }

  [Fact]
  public void PingPongMover_CarriesRidersByItsWorldDisplacementButNotByItsParents()
  {
    var platform = Platform();
    _world.Add("cart", "Cart", new Vector3(10f, 0f, 0f));
    _world.Turn("cart", new Vector3(0f, 180f, 0f));
    _world.Resize("cart", new Vector3(0.5f, 0.5f, 0.5f));
    Body("free", new Vector3(10f, 3f, 0f));
    Child("parented", "cart", new Vector3(0f, 8f, 0f));
    platform.onCollisionEnter("free");
    platform.onCollisionEnter("parented");

    Tick(platform, 0.25f);
    AssertVec(new Vector3(10f, 0f, -1f), _world.WorldPositionOf("me"));
    AssertVec(new Vector3(10f, 3f, -1f), _world.WorldPositionOf("free"));
    AssertVec(new Vector3(10f, 4f, -1f), _world.WorldPositionOf("parented"));

    _world.Place("frame", new Vector3(10f, 0f, 5f));
    Tick(platform, 0.25f);
    AssertVec(new Vector3(10f, 3f, -2f), _world.WorldPositionOf("free"));
    AssertVec(new Vector3(10f, 4f, -2f), _world.WorldPositionOf("parented"));
  }

  // "crate" rides on the platform with "lid" as its child and "knob" two levels below it; "pet" is a child of the
  // platform with "hat" as its own child.
  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void PingPongMover_MovesEachRiderOnceWhateverTheListingOrder(bool reversed)
  {
    string[] order = { "crate", "lid", "knob", "pet", "hat" };
    if (reversed)
    {
      Array.Reverse(order);
    }

    var platform = Platform();
    Body("crate", new Vector3(10f, 3f, 0f));
    Child("lid", "crate", new Vector3(0f, 1f, 0f));
    _world.Add("handle", "handle", new Vector3(0f, 1f, 0f));
    _world.Attach("handle", "lid");
    Child("knob", "handle", new Vector3(0f, 1f, 0f));
    Child("pet", "me", new Vector3(0f, 2f, 0f));
    Child("hat", "pet", new Vector3(0f, 1f, 0f));
    foreach (var uuid in order)
    {
      platform.onCollisionEnter(uuid);
    }

    Tick(platform, 0.25f);

    AssertVec(new Vector3(10f, 3f, -1f), _world.WorldPositionOf("crate"));
    AssertVec(new Vector3(10f, 4f, -1f), _world.WorldPositionOf("lid"));
    AssertVec(new Vector3(10f, 6f, -1f), _world.WorldPositionOf("knob"));
    AssertVec(new Vector3(10f, 4f, -1f), _world.WorldPositionOf("pet"));
    AssertVec(new Vector3(10f, 6f, -1f), _world.WorldPositionOf("hat"));
  }

  private void Collider(string uuid, string body, Vector3 local)
  {
    _world.Add(uuid, uuid, local);
    _world.Attach(uuid, body);
  }

  private void AssertBodyAt(float z)
  {
    AssertVec(new Vector3(10f, 1f, z), _world.WorldPositionOf("box"));
    AssertVec(new Vector3(11f, 3f, z), _world.WorldPositionOf("front"));
    AssertVec(new Vector3(9f, 3f, z), _world.WorldPositionOf("back"));
  }

  // "box" is one body below the platform's top, with colliders "front" and "back" above it.
  private PingPongMover PlatformUnderABox()
  {
    var platform = Platform();
    Body("box", new Vector3(10f, 1f, 0f));
    Collider("front", "box", new Vector3(1f, 2f, 0f));
    Collider("back", "box", new Vector3(-1f, 2f, 0f));
    return platform;
  }

  [Fact]
  public void PingPongMover_CarriesTheBodyOfATouchingCollider()
  {
    var platform = PlatformUnderABox();
    platform.onCollisionEnter("front");

    Tick(platform, 0.25f);

    AssertBodyAt(-1f);
  }

  [Fact]
  public void PingPongMover_CarriesABodyOnceWhileAnyOfItsCollidersTouches()
  {
    var platform = PlatformUnderABox();
    platform.onCollisionEnter("front");
    platform.onCollisionEnter("back");

    Tick(platform, 0.25f);
    AssertBodyAt(-1f);

    platform.onCollisionExit("front");
    Tick(platform, 0.25f);
    AssertBodyAt(-2f);

    platform.onCollisionExit("back");
    Tick(platform, 0.25f);
    AssertBodyAt(-2f);
  }

  // "lid" hangs under "crate" through "group", which has no Transform, so moving the crate leaves it behind.
  [Fact]
  public void PingPongMover_CarriesARiderCutOffByAnAncestorWithoutATransform()
  {
    var platform = Platform();
    Body("crate", new Vector3(10f, 3f, 0f));
    _world.Add("group", "group", Vector3.Zero);
    _world.Attach("group", "crate");
    _world.RemoveTransform("group");
    Child("lid", "group", new Vector3(10f, 4f, 0f));
    platform.onCollisionEnter("crate");
    platform.onCollisionEnter("lid");

    Tick(platform, 0.25f);

    AssertVec(new Vector3(10f, 3f, -1f), _world.WorldPositionOf("crate"));
    AssertVec(new Vector3(10f, 4f, -1f), _world.WorldPositionOf("lid"));
  }

  // A child of a rider that is below the top, and so not carried, is still carried itself.
  [Fact]
  public void PingPongMover_CarriesAChildWhoseParentIsNotCarried()
  {
    var platform = Platform();
    Body("post", new Vector3(10f, 0f, 0f));
    Child("flag", "post", new Vector3(0f, 3f, 0f));
    platform.onCollisionEnter("post");
    platform.onCollisionEnter("flag");

    Tick(platform, 0.25f);

    AssertVec(new Vector3(10f, 0f, 0f), _world.WorldPositionOf("post"));
    AssertVec(new Vector3(10f, 3f, -1f), _world.WorldPositionOf("flag"));
  }
}
