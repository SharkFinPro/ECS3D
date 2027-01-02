using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using System.Text.Json;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// List and struct fields: what they are described as, and how their JSON reads and writes.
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
    [ExposeToEditor("Waves")]
    public List<Wave> waves = new() { new Wave() };

    [ExposeToEditor, Range(0, 1)]
    public float[] weights = { 0.1f };

    [ExposeToEditor, AudioReference]
    public List<string> sounds = new();

    [ExposeToEditor]
    public Spawn? spawn = null;
  }

  [Fact]
  public void MapTypeName_MapsListsAndStructs()
  {
    foreach (var list in new[] { typeof(List<float>), typeof(int[]), typeof(List<bool>), typeof(string[]),
                                 typeof(List<Vector2>), typeof(Vector3[]), typeof(List<Mode>), typeof(List<Wave>),
                                 typeof(Spawn[]) })
    {
      Assert.Equal("list", Bridge.MapTypeName(list));
    }

    Assert.Equal("struct", Bridge.MapTypeName(typeof(Wave)));
    Assert.Equal("struct", Bridge.MapTypeName(typeof(Spawn)));
  }

  [Theory]
  [InlineData(typeof(List<List<int>>))]
  [InlineData(typeof(int[][]))]
  [InlineData(typeof(int[,]))]
  [InlineData(typeof(List<double>))]
  [InlineData(typeof(HashSet<int>))]
  [InlineData(typeof(Unmarked))]
  [InlineData(typeof(Empty))]
  [InlineData(typeof(NoDefault))]
  [InlineData(typeof(SavedSides))]
  [InlineData(typeof(NoMembers))]
  public void MapTypeName_RefusesNestedAndUnsupportedShapes(Type type)
  {
    Assert.Null(Bridge.MapTypeName(type));
  }

  [Fact]
  public void AFieldIsDescribedWithItsElementsAndMembers()
  {
    using var document = JsonDocument.Parse(Bridge.BuildExposedFieldsJson(new Fields()));
    var byName = document.RootElement.EnumerateArray().ToDictionary(f => f.GetProperty("name").GetString()!);

    var wave = byName["waves"].GetProperty("element");
    Assert.Equal("struct", wave.GetProperty("type").GetString());
    var members = wave.GetProperty("fields").EnumerateArray().ToList();
    Assert.Equal(new[] { "count", "delay", "offset" }, members.Select(m => m.GetProperty("name").GetString()));
    Assert.Equal(10, members[0].GetProperty("max").GetInt32());

    var weight = byName["weights"].GetProperty("element");
    Assert.Equal(1, weight.GetProperty("max").GetDouble());
    Assert.False(byName["weights"].TryGetProperty("max", out _));
    Assert.Equal("audio", byName["sounds"].GetProperty("element").GetProperty("asset").GetString());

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

    Assert.Equal($"[{widened}]", Json(new[] { 0.1f }, typeof(float[])));
    Assert.Equal($"{{\"count\":3,\"delay\":{widened},\"offset\":[{widened},0,0]}}",
                 Json(new Wave { offset = new Vector3(0.1f, 0, 0) }, typeof(Wave)));
    Assert.Equal("[null]", Json(new[] { float.NaN }, typeof(float[])));
  }

  [Fact]
  public void EveryElementKindRoundTrips()
  {
    void RoundTrips<T>(T value) =>
        Assert.Equal(Json(value, typeof(T)), Json(Read<T>(Json(value, typeof(T))), typeof(T)));

    RoundTrips(new List<float> { 1.5f, -2 });
    RoundTrips(new[] { 1, 2 });
    RoundTrips(new List<bool> { true, false });
    RoundTrips(new[] { "a", "" });
    RoundTrips(new List<Vector2> { new(1, 2) });
    RoundTrips(new[] { new Vector3(1, 2, 3) });
    RoundTrips(new List<Mode> { Mode.Chase });
    RoundTrips(new[] { new Spawn { target = "t", mode = Mode.Idle } });
    RoundTrips(new List<Wave> { new() { count = 8 } });
  }

  [Fact]
  public void ANullListReadsAsEmptyAndANullClassAsItsDefaults()
  {
    Assert.Equal("[]", Json(null, typeof(List<int>)));
    Assert.Equal(Json(new Spawn(), typeof(Spawn)), Json(null, typeof(Spawn)));
    Assert.StartsWith("[{\"target\":\"\"", Json(new Spawn?[] { null }, typeof(Spawn[])));
  }

  [Theory]
  [InlineData("[1,\"two\"]")]
  [InlineData("[1,2.5]")]
  [InlineData("{}")]
  public void ABadElementRefusesTheWholeList(string text)
  {
    var live = new List<int> { 7 };

    Assert.False(ScriptFieldJson.TryFromText(typeof(List<int>), text, out _, live));
    Assert.Equal(new[] { 7 }, live);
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

  [Serializable]
  private class Tagged
  {
    public int count;
    public float speed;
    private string tag = "";

    public string Tag { get => tag; set => tag = value; }
  }

  private static List<Tagged> Live(params (int Count, string Tag)[] elements) =>
      elements.Select(e => new Tagged { count = e.Count, Tag = e.Tag }).ToList();

  private static string Written(params int[] counts) =>
      $"[{string.Join(",", counts.Select(c => $"{{\"speed\":0,\"count\":{c}}}"))}]";

  private static string Tags(List<Tagged> list) => string.Join(",", list.Select(e => $"{e.count}{e.Tag}"));

  [Theory]
  [InlineData(new[] { 2, 3 }, "2b,3c")]
  [InlineData(new[] { 2, 1, 3 }, "2b,1a,3c")]
  [InlineData(new[] { 1, 9, 3 }, "1a,9b,3c")]
  [InlineData(new[] { 1, 2, 3, 3 }, "1a,2b,3c,3")]
  [InlineData(new[] { 9, 1, 2 }, "9,1a,2b")]
  public void AnElementsHiddenStateMovesWithIt(int[] written, string expected)
  {
    var read = Read<List<Tagged>>(Written(written), Live((1, "a"), (2, "b"), (3, "c")));

    Assert.Equal(expected, Tags(read));
  }

  [Fact]
  public void EqualElementsEachTakeOneSourceWithTheSameIndexFirst()
  {
    var live = Live((1, "a"), (1, "b"), (2, "c"));

    Assert.Equal("1b,1a", Tags(Read<List<Tagged>>(Written(1, 1), Live((2, "x"), (1, "b"), (1, "a")))
                               .AsEnumerable().Reverse().ToList()));
    Assert.Equal("2c,1b,1a", Tags(Read<List<Tagged>>(Written(2, 1, 1), live)));
    Assert.Equal("1a,1b,1", Tags(Read<List<Tagged>>(Written(1, 1, 1), Live((1, "a"), (1, "b")))));
  }

  [Fact]
  public void ANonFiniteElementKeepsItsNumberWhereverItMoves()
  {
    var infinite = float.NegativeInfinity;

    Assert.Equal(new[] { 5f, infinite, 0f },
                 Read<List<float>>("[5,null,null]", new List<float> { infinite, 5 }));

    var live = new List<Tagged> { new() { count = 1, speed = float.NaN, Tag = "a" }, new() { count = 2, Tag = "b" } };
    var read = Read<List<Tagged>>("[{\"count\":2,\"speed\":0},{\"count\":1,\"speed\":null}]", live);

    Assert.Equal("2b,1a", Tags(read));
    Assert.True(float.IsNaN(read[1].speed));
    Assert.Equal(new[] { new Vector2(0, 1) },
                 Read<List<Vector2>>("[[null,1]]", new List<Vector2>()));
    var tints = new List<Vector3> { new(infinite, 1, 2) };
    Assert.Equal(new[] { new Vector3(infinite, 5, 2) }, Read<List<Vector3>>("[[null,5,2]]", tints));
  }

  [Fact]
  public void ARestoredValueFallsBackPartByPart()
  {
    var skipped = new List<string>();
    var live = new List<Tagged> { new() { count = 7 } };
    Assert.True(ScriptFieldJson.TryFromText(typeof(List<Tagged>),
                                            "[{\"count\":\"two\",\"speed\":3},4,{\"count\":2}]",
                                            out var value, live, skipped.Add));

    var read = (List<Tagged>)value!;
    Assert.Equal(new[] { 7, 0, 2 }, read.Select(e => e.count));
    Assert.Equal(3f, read[0].speed);
    Assert.Equal(new[] { "[0].count", "[1]" }, skipped);

    Assert.True(ScriptFieldJson.TryFromText(typeof(string[]), "[\"a\",5]", out var texts, null, skipped.Add));
    Assert.Equal(new[] { "a", "" }, (string[])texts!);
    Assert.False(ScriptFieldJson.TryFromText(typeof(string[]), "{}", out _, null, skipped.Add));
    Assert.False(ScriptFieldJson.TryFromText(typeof(List<Tagged>), "[4]", out _, live));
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

    var waves = Read<List<Wave>>("[{\"count\":1},{}]", new List<Wave> { new() { delay = 5 } });
    Assert.Equal((1, 5f), (waves[0].count, waves[0].delay));
    Assert.Equal((3, 0.1f), (waves[1].count, waves[1].delay));
  }

  [Fact]
  public void AMemberIsReadUnderItsFormerNameUnlessTheCurrentOneIsThere()
  {
    Assert.Equal(4f, Read<Wave>("{\"pause\":4}").delay);
    Assert.Equal(6f, Read<Wave>("{\"pause\":4,\"delay\":6}").delay);
  }

  [Fact]
  public void AListPastTheCapIsRefused()
  {
    string Zeros(int count) => $"[{string.Join(",", Enumerable.Repeat("0", count))}]";

    Assert.True(ScriptFieldJson.TryFromText(typeof(int[]), Zeros(1024), out _));
    Assert.False(ScriptFieldJson.TryFromText(typeof(int[]), Zeros(1025), out _));
  }

  [Fact]
  public void OnlyAChangedListOrObjectIsAssignedAndAPreviewGetsItsOwnCopy()
  {
    var live = new List<Spawn> { new() };

    Assert.True(ScriptFieldComposite.IsUnchanged(live.GetType(), live,
                                                 Read<List<Spawn>>(Json(live, live.GetType()), live)));
    Assert.False(ScriptFieldComposite.IsUnchanged(live.GetType(), live, new List<Spawn>()));

    var copy = (List<Spawn>)ScriptFieldComposite.Copy(live.GetType(), live)!;
    copy[0].speed = 50;
    copy.Add(new Spawn());

    Assert.Single(live);
    Assert.Equal(0.1f, live[0].speed);
  }
}
