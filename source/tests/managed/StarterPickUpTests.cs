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
    FakeNatives.SetString("World.getChildren", "");
    FakeNatives.Set("World.objectExists", true);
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

  private void PickUpCrate()
  {
    Tick(true);
    Assert.Equal(new[] { "World.setParent(crate,hand,1)" }, CallsTo("World.setParent"));
    FakeNatives.SetString("World.getParent:crate", "hand");
    FakeNatives.Calls.Clear();
  }

  private static void AssertRestored()
  {
    Assert.Equal(new[] { "RigidBody.setDoGravity(crate,1)" }, CallsTo("RigidBody.setDoGravity"));
    Assert.Equal(new[] { "Collider.setIsTrigger(crate,0)" }, CallsTo("Collider.setIsTrigger"));
  }

  [Fact]
  public void AnObjectTakenAwayIsRestoredAndLeftWhereItIs()
  {
    PickUpCrate();

    FakeNatives.SetString("World.getParent:crate", "shelf");
    Tick(false);

    AssertRestored();
    Assert.Empty(CallsTo("World.setParent"));
    Assert.Empty(CallsTo("Transform.setPosition"));
  }

  [Fact]
  public void StoppingTheScriptPutsTheBodyBack()
  {
    PickUpCrate();

    _script.stop();

    AssertRestored();
    Assert.Equal(new[] { "World.setParent(crate,,1)" }, CallsTo("World.setParent"));
  }

  [Fact]
  public void ACarrierDestroyedWithItsChildrenKeptSendsTheBodyToTheRoot()
  {
    PickUpCrate();
    FakeNatives.SetString("World.getParent:crate", "vehicle");
    FakeNatives.Set("World.objectExists:hand", false);

    _script.stop();

    AssertRestored();
    Assert.Equal(new[] { "World.setParent(crate,,1)" }, CallsTo("World.setParent"));
  }

  [Fact]
  public void StoppingAfterTheCarriedObjectIsGoneDoesNothing()
  {
    PickUpCrate();
    FakeNatives.Set("World.objectExists:crate", false);

    _script.stop();

    Assert.Empty(CallsTo("World.setParent"));
    Assert.Empty(CallsTo("RigidBody.setDoGravity"));
  }

  [Fact]
  public void ABodyWithoutGravityAndWithATriggerGetsThoseBack()
  {
    FakeNatives.Set("RigidBody.getDoGravity", false);
    FakeNatives.Set("Collider.getIsTrigger", true);
    PickUpCrate();

    Tick(true);

    Assert.Equal(new[] { "RigidBody.setDoGravity(crate,0)" }, CallsTo("RigidBody.setDoGravity"));
    Assert.Equal(new[] { "Collider.setIsTrigger(crate,1)" }, CallsTo("Collider.setIsTrigger"));
  }

  [Theory]
  [InlineData("HingeJoint")]
  [InlineData("FixedJoint")]
  public void LeavesAJointedBody(string joint)
  {
    FakeNatives.Set($"ComponentOps.hasComponent:{joint}", true);

    Tick(true);

    Assert.Single(CallsTo("World.overlapSphere"));
    Assert.Empty(CallsTo("World.setParent"));
  }

  [Fact]
  public void LeavesAnObjectWithChildren()
  {
    FakeNatives.SetString("World.getChildren:crate", "lid");

    Tick(true);

    Assert.Single(CallsTo("World.overlapSphere"));
    Assert.Empty(CallsTo("World.setParent"));
  }

  [Fact]
  public void ARefusedNearestBodyLeavesTheNextToBeTaken()
  {
    FakeNatives.SetString("World.overlapSphere", "far,crate");
    FakeNatives.Set("Transform.getPosition:far", new Vector3(3, 0, 0));
    FakeNatives.Set("Transform.getPosition:crate", new Vector3(1, 0, 0));
    FakeNatives.Set("World.setParent:crate", false);

    Tick(true);

    Assert.Equal(new[] { "World.setParent(crate,hand,1)", "World.setParent(far,hand,1)" },
      CallsTo("World.setParent"));
    Assert.Equal(new[] { "RigidBody.setDoGravity(far,0)" }, CallsTo("RigidBody.setDoGravity"));
  }

  [Fact]
  public void AWallInTheWayPullsTheBodyInFrontOfIt()
  {
    // The hold point is 4 ahead and the wall 3 ahead, so a body of size 1 stops at 2: half the offset.
    FakeNatives.Set("Transform.getPosition:crate", new Vector3(0, 0, -4));
    FakeNatives.Set("Transform.getScale", Vector3.One);
    PickUpCrate();

    Tick(false);
    Assert.Equal(new[] { "Transform.setPosition(crate,0,0.5,-2)" }, CallsTo("Transform.setPosition"));

    FakeNatives.SetString("World.raycast", "wall,3,0,0,-3,0,0,1");
    Tick(false);

    Assert.Equal(new[] { "Transform.setPosition(crate,0,0.5,-2)", "Transform.setPosition(crate,0,0.25,-1)" },
      CallsTo("Transform.setPosition"));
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
