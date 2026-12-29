using System;
using System.Linq;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// PickUp against FakeNatives: what it takes, what it changes while carrying and what it puts back.
[Collection("BridgeInstances")]
public class StarterPickUpTests : IDisposable
{
  private const string Pressed = "InputUtils.wasKeyPressedThisTickForObject";

  private readonly IDisposable _natives = FakeNatives.Install();
  private readonly PickUp _script = new() { EntityId = "hand" };

  public StarterPickUpTests()
  {
    _script.initComponents();
    FakeNatives.Set("World.setParent", true);
    FakeNatives.Set("ComponentOps.hasComponent:RigidBody", true);
    FakeNatives.Set("ComponentOps.hasComponent:PlayerController", false);
    FakeNatives.Set("RigidBody.has", true);
    FakeNatives.Set("RigidBody.getDoGravity", true);
    FakeNatives.Set("Collider.has", true);
    FakeNatives.Set("Transform.has", true);
    FakeNatives.SetString("World.overlapSphere", "crate");
    FakeNatives.SetString("World.getParent", "");
  }

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  private void Tick(bool pressed)
  {
    FakeNatives.Set(Pressed, pressed);
    FakeNatives.Calls.Clear();
    _script.fixedUpdate(0.02f);
  }

  private static string[] CallsTo(string name) =>
    FakeNatives.Calls.Where(c => c.StartsWith(name + "(", StringComparison.Ordinal)).ToArray();

  [Fact]
  public void TheKeyPicksUpTheBodyAndTheNextPressDropsItAsItWas()
  {
    Tick(true);

    Assert.Equal(new[] { "World.setParent(crate,hand,1)" }, CallsTo("World.setParent"));
    Assert.Equal(new[] { "RigidBody.setDoGravity(crate,0)" }, CallsTo("RigidBody.setDoGravity"));
    Assert.Equal(new[] { "Collider.setIsTrigger(crate,1)" }, CallsTo("Collider.setIsTrigger"));
    Assert.Equal(new[] { "Transform.setPosition(crate,0,0.5,-2)" }, CallsTo("Transform.setPosition"));

    FakeNatives.SetString("World.getParent:crate", "hand");
    Tick(false);

    Assert.Empty(CallsTo("World.setParent"));
    Assert.Equal(new[] { "RigidBody.setVelocity(crate,0,0,0)" }, CallsTo("RigidBody.setVelocity"));

    Tick(true);

    Assert.Equal(new[] { "World.setParent(crate,,1)" }, CallsTo("World.setParent"));
    Assert.Equal(new[] { "RigidBody.setDoGravity(crate,1)" }, CallsTo("RigidBody.setDoGravity"));
    Assert.Equal(new[] { "Collider.setIsTrigger(crate,0)" }, CallsTo("Collider.setIsTrigger"));
  }

  [Fact]
  public void AnObjectTakenAwayIsForgotten()
  {
    Tick(true);
    Assert.Single(CallsTo("World.setParent"));

    // getParent no longer names this object.
    Tick(false);

    Assert.Empty(CallsTo("Transform.setPosition"));
    Assert.Empty(CallsTo("RigidBody.setVelocity"));
  }

  [Theory]
  [InlineData("RigidBody", false)]
  [InlineData("PlayerController", true)]
  public void LeavesAnObjectWithoutABodyAndAPlayersBody(string component, bool has)
  {
    FakeNatives.Set($"ComponentOps.hasComponent:{component}", has);

    Tick(true);

    Assert.Single(CallsTo("World.overlapSphere"));
    Assert.Empty(CallsTo("World.setParent"));
  }

  [Fact]
  public void LeavesAnObjectThatHasAParent()
  {
    FakeNatives.SetString("World.getParent:crate", "shelf");

    Tick(true);

    Assert.Single(CallsTo("World.overlapSphere"));
    Assert.Empty(CallsTo("World.setParent"));
  }

  [Fact]
  public void TakesTheNearestBody()
  {
    FakeNatives.SetString("World.overlapSphere", "far,crate");
    FakeNatives.Set("Transform.getPosition:far", new Vector3(3, 0, 0));
    FakeNatives.Set("Transform.getPosition:crate", new Vector3(1, 0, 0));

    Tick(true);

    Assert.Equal(new[] { "World.setParent(crate,hand,1)" }, CallsTo("World.setParent"));
  }
}
