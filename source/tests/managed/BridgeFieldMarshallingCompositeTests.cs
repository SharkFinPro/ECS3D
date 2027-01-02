using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using System.Text.Json;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Struct fields: what they are described as, and how their JSON reads and writes.
public class BridgeFieldMarshallingCompositeTests
{
  private enum Mode { Idle, Chase }

  [Serializable]
  private struct Wave
  {
    public Wave() { }

    [Range(0, 10)]
    public int count = 3;

    [FormerName("pause")]
    public float delay = 0.1f;

    public Vector3 offset = default;
    public List<int>? left = null;
    private int hidden = 4;
    public readonly int Hidden => hidden;
  }

  [Serializable]
  private class Spawn
  {
    [ExposeToEditor("Who"), ObjectReference]
    public string target = "";

    public Mode mode = Mode.Chase;
    public double untouched = 2.0;
    public float speed = 0.1f;
  }

  private struct Unmarked { public int count; }

  [Serializable]
  private struct Empty { public double only; }

  [Serializable]
  private class NoDefault
  {
    public NoDefault(int value) => count = value;
    public int count;
  }

  [Serializable]
  private struct Spot
  {
    public Vector2 at;
    public float size;
    public Vector3 tint;
  }

  [Serializable, Flags]
  private enum SavedSides { Left = 1, Right = 2 }

  [Serializable]
  private enum NoMembers { }

  private class Fields
  {
    [ExposeToEditor("Wave"), Range(0, 1)]
    public Wave wave = new();

    [ExposeToEditor]
    public Spawn? spawn = null;
  }

  [Fact]
  public void MapTypeName_MapsStructs()
  {
    Assert.Equal("struct", Bridge.MapTypeName(typeof(Wave)));
    Assert.Equal("struct", Bridge.MapTypeName(typeof(Spawn)));
  }

  [Theory]
  [InlineData(typeof(List<int>))]
  [InlineData(typeof(int[]))]
  [InlineData(typeof(HashSet<int>))]
  [InlineData(typeof(Unmarked))]
  [InlineData(typeof(Empty))]
  [InlineData(typeof(NoDefault))]
  [InlineData(typeof(SavedSides))]
  [InlineData(typeof(NoMembers))]
  public void MapTypeName_RefusesUnsupportedShapes(Type type)
  {
    Assert.Null(Bridge.MapTypeName(type));
  }

  [Fact]
  public void AFieldIsDescribedWithItsMembers()
  {
    using var document = JsonDocument.Parse(Bridge.BuildExposedFieldsJson(new Fields()));
    var byName = document.RootElement.EnumerateArray().ToDictionary(f => f.GetProperty("name").GetString()!);

    var members = byName["wave"].GetProperty("fields").EnumerateArray().ToList();
    Assert.Equal(new[] { "count", "delay", "offset" }, members.Select(m => m.GetProperty("name").GetString()));
    Assert.Equal(10, members[0].GetProperty("max").GetInt32());
    Assert.False(byName["wave"].TryGetProperty("max", out _));

    var target = byName["spawn"].GetProperty("fields")[0];
    Assert.True(target.GetProperty("object").GetBoolean());
    Assert.Equal("Who", target.GetProperty("displayName").GetString());
  }

  private static string Json(object? value, Type type) => ScriptFieldJson.ToJson(type, value);

  private static T Read<T>(string text, object? live = null)
  {
    Assert.True(ScriptFieldJson.TryFromText(typeof(T), text, out var value, live), text);
    return (T)value!;
  }

  [Fact]
  public void FloatsInsideListsAndStructsAreWidened()
  {
    var widened = ((double)0.1f).ToString("R", System.Globalization.CultureInfo.InvariantCulture);

    Assert.Equal($"{{\"count\":3,\"delay\":{widened},\"offset\":[{widened},0,0]}}",
                 Json(new Wave { offset = new Vector3(0.1f, 0, 0) }, typeof(Wave)));
  }

  [Fact]
  public void AStructRoundTripsAndANullClassReadsAsItsDefaults()
  {
    var spawn = new Spawn { target = "t", mode = Mode.Idle };

    Assert.Equal(Json(spawn, typeof(Spawn)), Json(Read<Spawn>(Json(spawn, typeof(Spawn))), typeof(Spawn)));
    Assert.Equal(Json(new Spawn(), typeof(Spawn)), Json(null, typeof(Spawn)));
  }

  [Fact]
  public void AVectorTwoInsideAStructIsWidened()
  {
    var widened = ((double)0.1f).ToString("R", System.Globalization.CultureInfo.InvariantCulture);

    Assert.StartsWith($"{{\"at\":[{widened},0],", Json(new Spot { at = new Vector2(0.1f, 0) }, typeof(Spot)));
  }

  [Fact]
  public void ANonFiniteMemberKeepsTheLiveValueAndTheOthersAreRead()
  {
    var live = new Spot { at = new Vector2(1, 2), size = float.NaN, tint = new Vector3(3, 4, 5) };

    var read = Read<Spot>("{\"at\":[null,7],\"size\":null,\"tint\":[6,6,6]}", live);

    Assert.Equal(new Vector2(1, 7), read.at);
    Assert.True(float.IsNaN(read.size));
    Assert.Equal(new Vector3(6, 6, 6), read.tint);
    Assert.False(ScriptFieldJson.TryFromText(typeof(Spot), "{\"at\":[null]}", out _, live));
    Assert.False(ScriptFieldJson.TryFromText(typeof(Spot), "{\"at\":[null,\"x\"]}", out _, live));
  }

  [Fact]
  public void ARestoredValueFallsBackPartByPart()
  {
    var skipped = new List<string>();
    var live = new Spawn { speed = 7 };

    Assert.True(ScriptFieldJson.TryFromText(typeof(Spawn), "{\"target\":\"door\",\"speed\":\"fast\"}",
                                            out var value, live, skipped.Add));

    var read = (Spawn)value!;
    Assert.Equal(("door", 7f), (read.target, read.speed));
    Assert.Equal(new[] { ".speed" }, skipped);
    Assert.False(ScriptFieldJson.TryFromText(typeof(Spawn), "[]", out _, null, skipped.Add));
  }

  [Fact]
  public void ABadMemberLeavesTheLiveObjectAsItWas()
  {
    var live = new Spawn { target = "old" };

    Assert.False(ScriptFieldJson.TryFromText(typeof(Spawn), "{\"target\":\"new\",\"speed\":\"fast\"}", out _,
                                             live));
    Assert.Equal("old", live.target);
  }

  [Fact]
  public void AMissingMemberKeepsTheLiveValueAndAnUnknownOneIsIgnored()
  {
    var live = new Spawn { target = "kept", untouched = 9 };

    var read = Read<Spawn>("{\"speed\":2,\"gone\":1}", live);

    Assert.NotSame(live, read);
    Assert.Equal(("kept", 2f, 9.0), (read.target, read.speed, read.untouched));
    Assert.Equal(0.1f, live.speed);
  }

  [Fact]
  public void AMemberIsReadUnderItsFormerNameUnlessTheCurrentOneIsThere()
  {
    Assert.Equal(4f, Read<Wave>("{\"pause\":4}").delay);
    Assert.Equal(6f, Read<Wave>("{\"pause\":4,\"delay\":6}").delay);
  }

  [Fact]
  public void OnlyAChangedObjectIsAssignedAndAPreviewGetsItsOwnCopy()
  {
    var live = new Spawn();

    Assert.True(ScriptFieldComposite.IsUnchanged(typeof(Spawn), live, Read<Spawn>(Json(live, typeof(Spawn)), live)));
    Assert.False(ScriptFieldComposite.IsUnchanged(typeof(Spawn), live, new Spawn { target = "other" }));

    var copy = (Spawn)ScriptFieldComposite.Copy(typeof(Spawn), live)!;
    copy.speed = 50;

    Assert.Equal(0.1f, live.speed);
  }
}
