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
  private record struct Wave
  {
    public Wave() { }

    [Range(0, 10)]
    public int count = 3;

    [FormerName("pause")]
    public float delay = 0.1f;

    public Vector3 offset = default;
    public List<int>? left;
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

  private record struct Unmarked { public int count; }

  [Serializable]
  private record struct Empty { public double only; }

  [Serializable]
  private class NoDefault
  {
    public NoDefault(int value) => count = value;
    public int count;
  }

  [Serializable]
  private record struct Spot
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
    public Spawn? spawn;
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
  public void ANonFiniteMemberKeepsTheLiveValueAndTheOthersAreRead()
  {
    var live = new Spot { at = new Vector2(1, 2), size = float.NaN, tint = new Vector3(3, 4, 5) };

    var read = Read<Spot>("{\"at\":[null,7],\"size\":null,\"tint\":[6,6,6]}", live);

    Assert.Equal(new Vector2(1, 7), read.at);
    Assert.True(float.IsNaN(read.size));
    Assert.Equal(new Vector3(6, 6, 6), read.tint);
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
      elements.Select(e => new Tagged { count = e.Count, speed = 0, Tag = e.Tag }).ToList();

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
