using System;
using System.Linq;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;
using Hit = ECS3DManagedTests.FakeWorldNatives.Hit;

namespace ECS3DManagedTests;

[Collection("BridgeInstances")]
public class WorldQueryWrapperTests : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();

  private const uint All = 0xFFFFFFFFu;

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  private static string Uuid(int n) => $"00000000-0000-0000-0000-{n:D12}";

  private static Hit MakeHit(int n) => new(Uuid(n), n, new Vector3(n, 2, 3), new Vector3(0, 1, 0));

  private static void Same(Hit expected, RaycastHit actual)
  {
    Assert.Equal(expected.Uuid, actual.objectUuid);
    Assert.Equal(expected.Distance, actual.distance);
    Assert.Equal(expected.Point, actual.point);
    Assert.Equal(expected.Normal, actual.normal);
  }

  private static string Call(string name, int shape, string ignore, string rest) => $"World.{name}({shape},{ignore},{rest})";

  private static string V(float x, float y, float z) => FormattableString.Invariant($"{new Vector3(x, y, z):G}");

  private static readonly Vector3 Center = new(1, 2, 3);
  private static readonly Vector3 Half = new(4, 5, 6);
  private static readonly Vector3 Turn = new(10, 20, 30);
  private static readonly Vector3 Along = new(0, -1, 0);

  private static string Fields(Vector3 direction, float maxDistance, Vector3 rotation, Vector3 half, float radius,
                               float height, uint mask, int triggers) =>
    string.Join(",", V(Center.X, Center.Y, Center.Z), V(direction.X, direction.Y, direction.Z), maxDistance,
      V(rotation.X, rotation.Y, rotation.Z), V(half.X, half.Y, half.Z), radius, height, mask, triggers);

  [Fact]
  public void RaycastAll_CopiesEveryHitInOrder()
  {
    var canned = Enumerable.Range(1, 50).Select(MakeHit).ToArray();
    FakeNatives.Set("World.raycastAll", canned);

    var hits = World.raycastAll(Center, Along, 9f, 5u, "me", true);
    FakeNatives.Set("World.raycastAll", new[] { MakeHit(99) });
    var later = World.raycastAll(Center, Along, 9f);

    Assert.Equal(50, hits.Length);
    for (var i = 0; i < hits.Length; i++)
    {
      Same(canned[i], hits[i]);
    }

    Same(MakeHit(99), Assert.Single(later));
    Assert.Equal(new[]
    {
      Call("raycastAll", 0, "me", Fields(Along, 9, Vector3.Zero, Vector3.Zero, 0, 0, 5, 1)),
      Call("raycastAll", 0, "", Fields(Along, 9, Vector3.Zero, Vector3.Zero, 0, 0, All, 0))
    }, FakeNatives.Calls);
  }

  [Fact]
  public void EachCast_PassesItsShapeAndOptionsAndCopiesTheHit()
  {
    FakeNatives.Set("World.shapeCast", MakeHit(7));

    Assert.True(World.sphereCast(Center, 0.5f, Along, 9f, out var sphere, 3u, "a", true));
    Assert.True(World.boxCast(Center, Half, Turn, Along, 9f, out var box, 3u, "b", true));
    Assert.True(World.capsuleCast(Center, 0.5f, 4f, Turn, Along, 9f, out var capsule, 3u, "c", true));

    Same(MakeHit(7), sphere);
    Same(MakeHit(7), box);
    Same(MakeHit(7), capsule);
    Assert.Equal(new[]
    {
      Call("shapeCast", 0, "a", Fields(Along, 9, Vector3.Zero, Vector3.Zero, 0.5f, 0, 3, 1)),
      Call("shapeCast", 1, "b", Fields(Along, 9, Turn, Half, 0, 0, 3, 1)),
      Call("shapeCast", 2, "c", Fields(Along, 9, Turn, Vector3.Zero, 0.5f, 4, 3, 1))
    }, FakeNatives.Calls);
  }

  [Fact]
  public void EachOverlap_PassesItsShapeAndOptionsAndCopiesTheUuids()
  {
    var canned = Enumerable.Range(1, 40).Select(Uuid).ToArray();
    FakeNatives.Set("World.overlapShape", canned);

    Assert.Equal(canned, World.overlapBox(Center, Half, Turn, 3u, "b", true));
    Assert.Equal(canned, World.overlapCapsule(Center, 0.5f, 4f, Turn, 3u, "c", true));

    Assert.Equal(new[]
    {
      Call("overlapShape", 1, "b", Fields(Vector3.Zero, 0, Turn, Half, 0, 0, 3, 1)),
      Call("overlapShape", 2, "c", Fields(Vector3.Zero, 0, Turn, Vector3.Zero, 0.5f, 4, 3, 1))
    }, FakeNatives.Calls);
  }

  [Fact]
  public void NothingFound_IsEmptyOrFalse()
  {
    var hit = new RaycastHit { distance = 5 };

    Assert.False(World.sphereCast(Center, 1f, Along, 9f, out hit));

    Assert.Equal(default, hit);
    Assert.Empty(World.raycastAll(Center, Along, 9f));
    Assert.Empty(World.overlapBox(Center, Half, Turn));
    Assert.Empty(World.overlapCapsule(Center, 1f, 4f, Turn));
  }

  private sealed class Probe : ScriptBase
  {
    internal void QueryEverything(uint mask, bool triggers)
    {
      raycastAll(Center, Along, 9f, mask, triggers);
      sphereCast(Center, 0.5f, Along, 9f, out _, mask, triggers);
      boxCast(Center, Half, Turn, Along, 9f, out _, mask, triggers);
      capsuleCast(Center, 0.5f, 4f, Turn, Along, 9f, out _, mask, triggers);
      overlapBox(Center, Half, Turn, mask, triggers);
      overlapCapsule(Center, 0.5f, 4f, Turn, mask, triggers);
    }
  }

  [Fact]
  public void ScriptBaseShortcuts_IgnoreTheScriptsOwnObject()
  {
    var probe = new Probe { EntityId = "self" };

    probe.QueryEverything(3u, true);

    Assert.Equal(new[]
    {
      Call("raycastAll", 0, "self", Fields(Along, 9, Vector3.Zero, Vector3.Zero, 0, 0, 3, 1)),
      Call("shapeCast", 0, "self", Fields(Along, 9, Vector3.Zero, Vector3.Zero, 0.5f, 0, 3, 1)),
      Call("shapeCast", 1, "self", Fields(Along, 9, Turn, Half, 0, 0, 3, 1)),
      Call("shapeCast", 2, "self", Fields(Along, 9, Turn, Vector3.Zero, 0.5f, 4, 3, 1)),
      Call("overlapShape", 1, "self", Fields(Vector3.Zero, 0, Turn, Half, 0, 0, 3, 1)),
      Call("overlapShape", 2, "self", Fields(Vector3.Zero, 0, Turn, Vector3.Zero, 0.5f, 4, 3, 1))
    }, FakeNatives.Calls);
  }

  // The native ScriptQuery and ScriptQueryHit assert the same offsets.
  [Fact]
  public void QueryStructs_MatchTheNativeLayout()
  {
    string[] request =
    {
      "ignoreUuid", "origin", "direction", "maxDistance", "rotation", "halfExtents", "radius", "height", "layerMask",
      "shape", "includeTriggers"
    };
    string[] record = { "distance", "point", "normal", "uuid" };

    Assert.Equal(new[] { 0, 8, 20, 32, 36, 48, 60, 64, 68, 72, 76 },
      request.Select(field => (int)Marshal.OffsetOf<QueryRequest>(field)).ToArray());
    Assert.Equal(80, Marshal.SizeOf<QueryRequest>());
    Assert.Equal(new[] { 0, 4, 16, 28 },
      record.Select(field => (int)Marshal.OffsetOf<QueryRecord>(field)).ToArray());
    Assert.Equal(64, Marshal.SizeOf<QueryRecord>());
  }
}
