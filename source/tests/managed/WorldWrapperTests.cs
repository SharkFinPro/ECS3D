using System;
using System.Globalization;
using System.Linq;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// World's native-backed calls, against FakeNatives. NativeBindings is static, so this shares the
// BridgeInstances collection and runs serially.
[Collection("BridgeInstances")]
public class WorldWrapperTests : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  [Fact]
  public void FindObjectByName_PassesNameAndReturnsNativeString()
  {
    FakeNatives.SetString("World.findObjectByName", "uuid-7");

    Assert.Equal("uuid-7", World.findObjectByName("café"));
    Assert.Equal(new[] { "World.findObjectByName(café)" }, FakeNatives.Calls);
  }

  [Fact]
  public void FindObjectByName_NullFromNativeIsEmptyString()
  {
    FakeNatives.SetString("World.findObjectByName", "found");
    Assert.Equal("found", World.findObjectByName("nobody"));

    FakeNatives.SetString("World.findObjectByName", null);
    Assert.Equal("", World.findObjectByName("nobody"));
  }

  [Fact]
  public void GetObjectName_PassesUuidAndReturnsName()
  {
    FakeNatives.SetString("World.getObjectName", "Player");

    Assert.Equal("Player", World.getObjectName("u-1"));
    Assert.Equal(new[] { "World.getObjectName(u-1)" }, FakeNatives.Calls);
  }

  [Fact]
  public void SetObjectName_PassesUuidAndNameAndReturnsNativeAnswer()
  {
    FakeNatives.Set("World.setObjectName", true);
    Assert.True(World.setObjectName("u-1", "Player 2"));

    FakeNatives.Set("World.setObjectName", false);
    Assert.False(World.setObjectName("u-2", "X"));

    Assert.Equal(new[] { "World.setObjectName(u-1,Player 2)", "World.setObjectName(u-2,X)" }, FakeNatives.Calls);
  }

  [Fact]
  public void ObjectExists_ReflectsNativeAnswer()
  {
    FakeNatives.Set("World.objectExists", true);
    Assert.True(World.objectExists("u-1"));

    FakeNatives.Set("World.objectExists", false);
    Assert.False(World.objectExists("u-1"));
  }

  [Fact]
  public void GetPlayerSlots_ParsesCommaList_AndIsEmptyWhenNativeHasNone()
  {
    FakeNatives.SetString("World.getPlayerSlots", "0,2,255");
    Assert.Equal(new[] { 0, 2, 255 }, World.getPlayerSlots());

    FakeNatives.SetString("World.getPlayerSlots", "");
    Assert.Empty(World.getPlayerSlots());
  }

  [Fact]
  public void GetAllObjects_SplitsCommaList()
  {
    FakeNatives.SetString("World.getAllObjectUuids", "a,b,c");

    Assert.Equal(new[] { "a", "b", "c" }, World.getAllObjects());
  }

  [Fact]
  public void GetAllObjects_EmptyOrNullIsEmptyArray()
  {
    FakeNatives.SetString("World.getAllObjectUuids", "solo");
    Assert.Equal(new[] { "solo" }, World.getAllObjects());

    FakeNatives.SetString("World.getAllObjectUuids", "");
    Assert.Empty(World.getAllObjects());

    FakeNatives.SetString("World.getAllObjectUuids", null);
    Assert.Empty(World.getAllObjects());
  }

  [Fact]
  public void TryGetTransform_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("Transform.has", false);
    Assert.False(World.tryGetTransform("u-1", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("Transform.has", true);
    Assert.True(World.tryGetTransform("u-1", out var found));
    Assert.NotNull(found);

    found.move(1f, 2f, 3f);
    Assert.Equal("Transform.move(u-1,1,2,3)", FakeNatives.Calls[^1]);
  }

  [Fact]
  public void TryGetRigidBody_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("RigidBody.has", false);
    Assert.False(World.tryGetRigidBody("u-2", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("RigidBody.has", true);
    Assert.True(World.tryGetRigidBody("u-2", out var found));

    found.setMass(4f);
    Assert.Equal("RigidBody.setMass(u-2,4)", FakeNatives.Calls[^1]);
  }

  [Fact]
  public void TryGetCollider_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("Collider.has", false);
    Assert.False(World.tryGetCollider("u-3", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("Collider.has", true);
    Assert.True(World.tryGetCollider("u-3", out var found));

    FakeNatives.Set("Collider.getShape", (int)ColliderShape.Sphere);
    Assert.Equal(ColliderShape.Sphere, found.getShape());
    Assert.Equal("Collider.getShape(u-3)", FakeNatives.Calls[^1]);
  }

  [Fact]
  public void TryGetModelRenderer_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("ModelRenderer.has", false);
    Assert.False(World.tryGetModelRenderer("u-4", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("ModelRenderer.has", true);
    Assert.True(World.tryGetModelRenderer("u-4", out var found));

    found.setShouldRender(true);
    Assert.Equal("ModelRenderer.setShouldRender(u-4,1)", FakeNatives.Calls[^1]);
  }

  [Fact]
  public void TryGetLightRenderer_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("LightRenderer.has", false);
    Assert.False(World.tryGetLightRenderer("u-5", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("LightRenderer.has", true);
    Assert.True(World.tryGetLightRenderer("u-5", out var found));

    found.setAmbient(0.5f);
    Assert.Equal("LightRenderer.setAmbient(u-5,0.5)", FakeNatives.Calls[^1]);
  }

  [Fact]
  public void TryGetPlayerController_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("PlayerController.has", false);
    Assert.False(World.tryGetPlayerController("u-6", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("PlayerController.has", true);
    Assert.True(World.tryGetPlayerController("u-6", out var found));

    found.setPlayerSlot(2);
    Assert.Equal("PlayerController.setPlayerSlot(u-6,2)", FakeNatives.Calls[^1]);
  }

  [Fact]
  public void Spawn_PassesNameAndPositionAndReturnsUuid()
  {
    FakeNatives.SetString("World.spawnObject", "new-uuid");

    Assert.Equal("new-uuid", World.spawn("Crate", 1f, 2f, 3f));
    Assert.Equal("new-uuid", World.spawn("Crate", new Vector3(4f, 5f, 6f)));
    Assert.Equal(new[] { "World.spawnObject(Crate,1,2,3)", "World.spawnObject(Crate,4,5,6)" }, FakeNatives.Calls);
  }

  [Fact]
  public void Spawn_NativeFailureIsEmptyString()
  {
    FakeNatives.SetString("World.spawnObject", "ok");
    Assert.Equal("ok", World.spawn("Crate", 0f, 0f, 0f));

    FakeNatives.SetString("World.spawnObject", null);
    Assert.Equal("", World.spawn("Crate", 0f, 0f, 0f));
  }

  [Fact]
  public void SpawnPrefab_PassesUuidAndPositionAndReturnsRoot()
  {
    FakeNatives.SetString("World.spawnPrefab", "root-uuid");

    Assert.Equal("root-uuid", World.spawnPrefab("prefab-1", 1f, 2f, 3f));
    Assert.Equal("root-uuid", World.spawnPrefab("prefab-1", new Vector3(7f, 8f, 9f)));
    Assert.Equal(new[] { "World.spawnPrefab(prefab-1,1,2,3)", "World.spawnPrefab(prefab-1,7,8,9)" },
                 FakeNatives.Calls);
  }

  [Fact]
  public void SpawnPrefab_UnknownPrefabIsEmptyString()
  {
    FakeNatives.SetString("World.spawnPrefab", "root-uuid");
    Assert.Equal("root-uuid", World.spawnPrefab("known", 0f, 0f, 0f));

    FakeNatives.SetString("World.spawnPrefab", "");
    Assert.Equal("", World.spawnPrefab("missing", 0f, 0f, 0f));
  }

  [Fact]
  public void SpawnEffect_PassesUuidPositionAndRotationAndReturnsTheUuid()
  {
    FakeNatives.SetString("World.spawnEffect", "fx-uuid");

    Assert.Equal("fx-uuid", World.spawnEffect("effect-1", new Vector3(1f, 2f, 3f), new Vector3(10f, 20f, 30f)));
    Assert.Equal("fx-uuid", World.spawnEffect("effect-1", new Vector3(7f, 8f, 9f)));
    Assert.Equal(new[] { "World.spawnEffect(effect-1,1,2,3,10,20,30)", "World.spawnEffect(effect-1,7,8,9,0,0,0)" },
                 FakeNatives.Calls);
  }

  [Fact]
  public void SpawnEffect_RefusalIsEmptyString()
  {
    FakeNatives.SetString("World.spawnEffect", "fx-uuid");
    Assert.Equal("fx-uuid", World.spawnEffect("known", Vector3.Zero));

    FakeNatives.SetString("World.spawnEffect", "");
    Assert.Equal("", World.spawnEffect("missing", Vector3.Zero));
  }

  [Fact]
  public void PlaySoundFor_PassesTheSlotAheadOfTheSoundAndReturnsTheResult()
  {
    FakeNatives.Set("World.playSoundFor", true);
    Assert.True(World.playSoundFor(3, "clip-1", new Vector3(1f, 2f, 3f)));
    Assert.True(World.playSoundFor(0, "clip-2", new Vector3(4f, 5f, 6f), 0.5f, AudioGroup.Voice));
    FakeNatives.Set("World.playSoundFor", false);
    Assert.False(World.playSoundFor(-1, "missing", Vector3.Zero));

    Assert.Equal(new[]
    {
      "World.playSoundFor(3,clip-1,1,2,3,1,1)", "World.playSoundFor(0,clip-2,4,5,6,0.5,2)",
      "World.playSoundFor(-1,missing,0,0,0,1,1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void PlaySound_PassesClipPositionVolumeAndGroupAndReturnsTheResult()
  {
    FakeNatives.Set("World.playSound", true);
    Assert.True(World.playSound("clip-1", new Vector3(1f, 2f, 3f)));
    Assert.True(World.playSound("clip-2", new Vector3(4f, 5f, 6f), 0.5f, AudioGroup.Voice));

    FakeNatives.Set("World.playSound", false);
    Assert.False(World.playSound("missing", Vector3.Zero));

    Assert.Equal(new[]
    {
      "World.playSound(clip-1,1,2,3,1,1)", "World.playSound(clip-2,4,5,6,0.5,2)",
      "World.playSound(missing,0,0,0,1,1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void PlaySound_WithDistancesAndPitch_PassesThemToTheShapedBindings()
  {
    FakeNatives.Set("World.playSoundShaped", true);
    FakeNatives.Set("World.playSoundShapedFor", true);
    Assert.True(World.playSound("clip-1", new Vector3(1f, 2f, 3f), 0.5f, AudioGroup.Voice, 10f, 20f, 1.5f));
    Assert.True(World.playSoundFor(3, "clip-2", new Vector3(4f, 5f, 6f), 1f, AudioGroup.Effects, 2f, 8f, 0.5f));

    FakeNatives.Set("World.playSoundShaped", false);
    FakeNatives.Set("World.playSoundShapedFor", false);
    Assert.False(World.playSound("missing", Vector3.Zero, 1f, AudioGroup.Effects, 5f, 250f, 1f));
    Assert.False(World.playSoundFor(-1, "missing", Vector3.Zero, 1f, AudioGroup.Effects, 5f, 250f, 1f));

    Assert.Equal(new[]
    {
      "World.playSoundShaped(clip-1,1,2,3,0.5,2,10,20,1.5)",
      "World.playSoundShapedFor(3,clip-2,4,5,6,1,1,2,8,0.5)",
      "World.playSoundShaped(missing,0,0,0,1,1,5,250,1)",
      "World.playSoundShapedFor(-1,missing,0,0,0,1,1,5,250,1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void PreloadSound_PassesTheClipAndReturnsTheAnswer()
  {
    FakeNatives.Set("World.preloadSound", true);
    Assert.True(World.preloadSound("clip-1"));
    FakeNatives.Set("World.preloadSound", false);
    Assert.False(World.preloadSound("missing"));

    Assert.Equal(new[] { "World.preloadSound(clip-1)", "World.preloadSound(missing)" }, FakeNatives.Calls);
  }

  [Fact]
  public void Destroy_TakesTheChildrenUnlessAskedToKeepThem()
  {
    World.destroy("u-9");
    World.destroy("u-10", keepChildren: true);

    Assert.Equal(new[] { "World.destroyObject(u-9,0)", "World.destroyObject(u-10,1)" }, FakeNatives.Calls);
  }

  [Fact]
  public void Raycast_ParsesHitFromNativeString()
  {
    FakeNatives.SetString("World.raycast", "hit-uuid,2.5,1,2,3,0,1,0");

    var ok = World.raycast(new Vector3(1f, 2f, 3f), new Vector3(0f, 0f, -1f), 50f, out var hit, 0x6u, "me");

    Assert.True(ok);
    Assert.Equal("hit-uuid", hit.objectUuid);
    Assert.Equal(2.5f, hit.distance);
    Assert.Equal(new Vector3(1f, 2f, 3f), hit.point);
    Assert.Equal(new Vector3(0f, 1f, 0f), hit.normal);
    Assert.Equal(new[] { "World.raycast(1,2,3,0,0,-1,50,6,me,0)" }, FakeNatives.Calls);
  }

  [Fact]
  public void Raycast_DefaultsToAllLayersAndNoIgnore()
  {
    FakeNatives.SetString("World.raycast", "");

    World.raycast(Vector3.Zero, Vector3.UnitX, 1f, out _);

    Assert.Equal(new[] { "World.raycast(0,0,0,1,0,0,1,4294967295,,0)" }, FakeNatives.Calls);
  }

  [Fact]
  public void Raycast_ParsesFractionsAndNegativesIndependentOfCulture()
  {
    var previous = CultureInfo.CurrentCulture;
    CultureInfo.CurrentCulture = new CultureInfo("de-DE");
    try
    {
      FakeNatives.SetString("World.raycast", "h,0.25,-1.5,2.5,-3.5,0,0,-1");

      Assert.True(World.raycast(Vector3.Zero, Vector3.UnitZ, 9f, out var hit));
      Assert.Equal(0.25f, hit.distance);
      Assert.Equal(new Vector3(-1.5f, 2.5f, -3.5f), hit.point);
      Assert.Equal(new Vector3(0f, 0f, -1f), hit.normal);
    }
    finally
    {
      CultureInfo.CurrentCulture = previous;
    }
  }

  [Fact]
  public void Raycast_EmptyStringIsMissWithDefaultHit()
  {
    FakeNatives.SetString("World.raycast", "hit,1,0,0,0,0,1,0");
    Assert.True(World.raycast(Vector3.Zero, Vector3.UnitX, 1f, out _));

    FakeNatives.SetString("World.raycast", "");
    Assert.False(World.raycast(Vector3.Zero, Vector3.UnitX, 1f, out var hit));
    Assert.Null(hit.objectUuid);
    Assert.Equal(0f, hit.distance);
  }

  [Fact]
  public void Raycast_WrongFieldCountIsMiss()
  {
    FakeNatives.SetString("World.raycast", "hit,1,0,0,0,0,1,0");
    Assert.True(World.raycast(Vector3.Zero, Vector3.UnitX, 1f, out _));

    FakeNatives.SetString("World.raycast", "hit,1,0,0,0,0,1");
    Assert.False(World.raycast(Vector3.Zero, Vector3.UnitX, 1f, out var hit));
    Assert.Null(hit.objectUuid);
  }

  [Fact]
  public void OverlapSphere_ParsesListAndPassesArguments()
  {
    FakeNatives.SetString("World.overlapSphere", "a,b");

    var result = World.overlapSphere(new Vector3(1f, 2f, 3f), 4f, 0x3u, "me");

    Assert.Equal(new[] { "a", "b" }, result);
    Assert.Equal(new[] { "World.overlapSphere(1,2,3,4,3,me,0)" }, FakeNatives.Calls);
  }

  [Fact]
  public void Queries_PassIncludeTriggersToNative()
  {
    FakeNatives.SetString("World.raycast", "");
    FakeNatives.SetString("World.overlapSphere", "");

    World.raycast(Vector3.Zero, Vector3.UnitX, 1f, out _, includeTriggers: true);
    World.overlapSphere(Vector3.Zero, 1f, includeTriggers: true);

    Assert.Equal(new[]
    {
      "World.raycast(0,0,0,1,0,0,1,4294967295,,1)",
      "World.overlapSphere(0,0,0,1,4294967295,,1)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void OverlapSphere_EmptyIsEmptyArray()
  {
    FakeNatives.SetString("World.overlapSphere", "only");
    Assert.Single(World.overlapSphere(Vector3.Zero, 1f));

    FakeNatives.SetString("World.overlapSphere", "");
    Assert.Empty(World.overlapSphere(Vector3.Zero, 1f));
  }

  [Fact]
  public void ComponentOps_PassTypeNameAndUuidAndReturnNativeAnswer()
  {
    FakeNatives.Set("ComponentOps.hasComponent", true);
    FakeNatives.Set("ComponentOps.addComponent", true);
    FakeNatives.Set("ComponentOps.removeComponent", false);

    Assert.True(World.hasComponent("u-1", "RigidBody"));
    Assert.True(World.addComponent("u-1", "Box"));
    Assert.False(World.removeComponent("u-1", "Sphere"));

    Assert.Equal(new[]
    {
      "ComponentOps.hasComponent(u-1,RigidBody)",
      "ComponentOps.addComponent(u-1,Box)",
      "ComponentOps.removeComponent(u-1,Sphere)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void GetComponentTypes_SplitsListAndEmptyIsEmptyArray()
  {
    FakeNatives.SetString("ComponentOps.getComponentTypes", "Transform,RigidBody");
    Assert.Equal(new[] { "Transform", "RigidBody" }, World.getComponentTypes("u-1"));
    Assert.Equal("ComponentOps.getComponentTypes(u-1)", FakeNatives.Calls.Single());

    FakeNatives.SetString("ComponentOps.getComponentTypes", "");
    Assert.Empty(World.getComponentTypes("u-1"));
  }

  [Fact]
  public void GetParent_PassesUuidAndReturnsParent()
  {
    FakeNatives.SetString("World.getParent", "p-1");

    Assert.Equal("p-1", World.getParent("u-1"));
    Assert.Equal(new[] { "World.getParent(u-1)" }, FakeNatives.Calls);
  }

  [Fact]
  public void GetChildren_SplitsListAndEmptyIsEmptyArray()
  {
    FakeNatives.SetString("World.getChildren", "a,b");
    Assert.Equal(new[] { "a", "b" }, World.getChildren("u-1"));

    FakeNatives.SetString("World.getChildren", "");
    Assert.Empty(World.getChildren("u-1"));
  }

  [Fact]
  public void FindChild_PassesUuidAndName()
  {
    FakeNatives.SetString("World.findChild", "c-1");

    Assert.Equal("c-1", World.findChild("u-1", "Muzzle"));
    Assert.Equal(new[] { "World.findChild(u-1,Muzzle)" }, FakeNatives.Calls);
  }

  [Fact]
  public void SetParent_KeepsTheWorldTransformUnlessToldNotTo()
  {
    FakeNatives.Set("World.setParent", true);

    Assert.True(World.setParent("u-1", "p-1"));
    Assert.True(World.setParent("u-1", "", false));

    Assert.Equal(new[] { "World.setParent(u-1,p-1,1)", "World.setParent(u-1,,0)" }, FakeNatives.Calls);
  }

  [Fact]
  public void LoadScene_PassesTheNameAndTheCarriedUuids()
  {
    FakeNatives.Set("World.loadScene", true);

    Assert.True(World.loadScene("Level", "u-1", "u-2"));
    Assert.True(World.loadScene("Level"));
    Assert.True(World.loadScene("Level", ""));

    Assert.Equal(new[]
    {
      "World.loadScene(Level,u-1,u-2)", "World.loadScene(Level,)", "World.loadScene(Level,(empty))"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void SpawnUnderAParent_PlacesInWorldSpaceThenMovesIt()
  {
    FakeNatives.Set("World.objectExists", true);
    FakeNatives.SetString("World.spawnObject", "s-1");
    FakeNatives.SetString("World.spawnPrefab", "s-2");
    FakeNatives.Set("Transform.has", true);
    FakeNatives.Set("World.setParent", true);

    Assert.Equal("s-1", World.spawn("Shot", new Vector3(1, 2, 3), new Vector3(0, 90, 0), "p-1"));
    Assert.Equal("s-2", World.spawnPrefab("pre", new Vector3(4, 5, 6), Vector3.Zero, ""));

    Assert.Equal(new[] { "Transform.setRotation(s-1,0,90,0)", "Transform.setRotation(s-2,0,0,0)" },
      FakeNatives.Calls.Where(c => c.StartsWith("Transform.setRotation", StringComparison.Ordinal)));
    Assert.Equal(new[] { "World.setParent(s-1,p-1,1)" },
      FakeNatives.Calls.Where(c => c.StartsWith("World.setParent", StringComparison.Ordinal)));
    Assert.True(FakeNatives.Calls.IndexOf("Transform.setRotation(s-1,0,90,0)") <
                FakeNatives.Calls.IndexOf("World.setParent(s-1,p-1,1)"));
  }

  [Fact]
  public void SpawnPrefabUnderAParent_MovesTheSpawnedRoot()
  {
    FakeNatives.Set("World.objectExists", true);
    FakeNatives.SetString("World.spawnPrefab", "s-2");
    FakeNatives.Set("Transform.has", true);
    FakeNatives.Set("World.setParent", true);

    Assert.Equal("s-2", World.spawnPrefab("pre", Vector3.Zero, Vector3.Zero, "p-1"));

    Assert.Contains("World.setParent(s-2,p-1,1)", FakeNatives.Calls);
  }

  [Fact]
  public void SpawnUnderAParent_DestroysAnObjectWithoutATransform()
  {
    FakeNatives.Set("World.objectExists", true);
    FakeNatives.SetString("World.spawnPrefab", "s-2");
    FakeNatives.Set("Transform.has", false);

    Assert.Equal("", World.spawnPrefab("pre", Vector3.Zero, Vector3.Zero, "p-1"));

    Assert.Contains("World.destroyObject(s-2,0)", FakeNatives.Calls);
  }

  [Fact]
  public void SpawnUnderAParent_LeavesNothingBehindWhenTheParentIsRefused()
  {
    FakeNatives.SetString("World.spawnObject", "s-1");
    FakeNatives.Set("Transform.has", true);
    FakeNatives.Set("World.setParent", false);

    FakeNatives.Set("World.objectExists", false);
    Assert.Equal("", World.spawn("Shot", Vector3.Zero, Vector3.Zero, "gone"));
    Assert.DoesNotContain(FakeNatives.Calls, c => c.StartsWith("World.spawnObject", StringComparison.Ordinal));

    FakeNatives.Set("World.objectExists", true);
    Assert.Equal("", World.spawn("Shot", Vector3.Zero, Vector3.Zero, "p-1"));
    Assert.Contains("World.destroyObject(s-1,0)", FakeNatives.Calls);
  }
}
