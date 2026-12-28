using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using System.Text.Json;
using ScriptBridge;
using Xunit;
using static ECS3DManagedTests.BridgeEntryPointTests;

namespace ECS3DManagedTests;

// Exposed fields declared on a script's base classes, the private ones included.
[Collection("BridgeInstances")]
public sealed unsafe class InheritedExposedFieldsTests : IDisposable
{
  private abstract class Reacher : ScriptBase
  {
    [ExposeToEditor("Reach")]
    private float m_reach = 2f;

    [ExposeToEditor]
    [Color]
    private Vector3 m_tint = Vector3.One;

    [ExposeToEditor]
    [PrefabReference]
    private string m_prefab = "";

    private readonly float m_secret = 1f;

    public float Reach => m_reach;
    public float Secret => m_secret;
  }

  private class Grabber : Reacher
  {
    [ExposeToEditor]
    private int m_fingers = 5;
  }

  private sealed class LongGrabber : Grabber
  {
    [ExposeToEditor]
    private bool m_locked = true;
  }

  private class ShadowedBase : ScriptBase
  {
    [ExposeToEditor("Base value")]
    private float m_value = 1f;

    [ExposeToEditor("Base hidden")]
    private float m_hidden = 2f;

    [ExposeToEditor("Base typed")]
    private float m_typed = 3f;

    public float BaseValue => m_value;
  }

  private sealed class Shadowing : ShadowedBase
  {
    [ExposeToEditor("Derived value")]
    private float m_value = 10f;

    // Not exposed: the base field of the same name stays the script's field.
    private readonly float m_hidden = 20f;

    // Exposed but unsupported: it hides the base field and is not a field of the script itself.
    [ExposeToEditor]
    private double m_typed = 30.0;

    public float DerivedValue => m_value;
    public double Unused => m_hidden + m_typed;
  }

  private abstract class TunedRound : SceneScript
  {
    [ExposeToEditor]
    private float m_limit = 2.5f;

    public float Limit => m_limit;
  }

  private sealed class Round : TunedRound
  {
    // The preview runs on a copy, so what it saw is reported through here.
    internal static readonly List<float> Previewed = new();

    public override void preview(float time) => Previewed.Add(Limit * time);
  }

  private const string Uuid = "inherited-uuid";

  public InheritedExposedFieldsTests() => Bridge.ResetForTests();

  public void Dispose() => Bridge.ResetForTests();

  private static List<string> Names(object instance) =>
    Bridge.SupportedExposedFields(instance).Select(f => f.Name).ToList();

  [Fact]
  public void InheritedPrivateFieldsAreListedMostDerivedFirstWithTheirAttributes()
  {
    using var doc = JsonDocument.Parse(Bridge.BuildExposedFieldsJson(new LongGrabber()));
    var fields = doc.RootElement.EnumerateArray().ToList();

    Assert.Equal(new[] { "m_locked", "m_fingers", "m_reach", "m_tint", "m_prefab" },
                 fields.Select(f => f.GetProperty("name").GetString()));
    Assert.Equal("Reach", fields[2].GetProperty("displayName").GetString());
    Assert.True(fields[3].GetProperty("color").GetBoolean());
    Assert.Equal("prefab", fields[4].GetProperty("asset").GetString());
  }

  [Fact]
  public void AnInheritedPrivateFieldIsReadAndWrittenThroughTheEntryPoints()
  {
    var script = new LongGrabber();
    Bridge.AddInstance(Uuid, nameof(LongGrabber), script);
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float, void> set = &Bridge.setFieldFloat;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float> get = &Bridge.getFieldFloat;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8(nameof(LongGrabber));
    using var reach = new NativeUtf8("m_reach");

    Assert.Equal(2f, get(u.Ptr, c.Ptr, reach.Ptr));
    set(u.Ptr, c.Ptr, reach.Ptr, 7.5f);

    Assert.Equal(7.5f, script.Reach);
    Assert.Equal(7.5f, get(u.Ptr, c.Ptr, reach.Ptr));
  }

  [Fact]
  public void ABaseFieldWithoutTheAttributeStaysHidden()
  {
    var script = new LongGrabber();

    Assert.NotNull(Bridge.FindExposedField(script, "m_reach"));
    Assert.DoesNotContain("m_secret", Names(script));
    Assert.Null(Bridge.FindExposedField(script, "m_secret"));
  }

  [Fact]
  public void TheMostDerivedExposedFieldOfAShadowedNameIsTheOnlyOne()
  {
    var script = new Shadowing();

    Assert.Equal(new[] { "m_value", "m_hidden" }, Names(script));
    Assert.Equal(10f, Bridge.ReadExposedField(script, "m_value"));
    Bridge.FindExposedField(script, "m_value")!.SetValue(script, 11f);
    Assert.Equal((11f, 1f), (script.DerivedValue, script.BaseValue));
  }

  [Fact]
  public void ListAndFindAgreeOnEveryShadowedName()
  {
    var script = new Shadowing();

    // A derived field without the attribute leaves the base one in place.
    Assert.Contains("m_hidden", Names(script));
    Assert.Equal(2f, Bridge.ReadExposedField(script, "m_hidden"));

    // A derived exposed field of an unsupported type hides the base one from both.
    Assert.DoesNotContain("m_typed", Names(script));
    Assert.Null(Bridge.FindExposedField(script, "m_typed"));
    Assert.False(Bridge.TryReadSupportedExposedField(script, "m_typed", out _));
  }

  [Fact]
  public void ASceneScriptBasesPrivateFieldIsEditedAndCarriedIntoAPreview()
  {
    var round = new Round();
    Bridge.AddInstance(Uuid, nameof(Round), round);

    Assert.Equal(new[] { "m_limit" }, Names(round));
    Bridge.FindExposedField(round, "m_limit")!.SetValue(round, 4f);
    Assert.Equal(4f, round.Limit);

    Round.Previewed.Clear();
    var time = 0.5f;
    Assert.True(Bridge.PreviewSceneScript(Uuid, nameof(Round), ref time));
    Assert.Equal(new[] { 2f }, Round.Previewed);
  }
}
