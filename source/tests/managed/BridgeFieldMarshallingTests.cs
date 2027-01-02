using System;
using System.Numerics;
using System.Text.Json;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Bridge's [UnmanagedCallersOnly] entry points marshal IntPtr strings and read/write _instances, but the
// reflection/JSON/conversion logic underneath does not touch native function pointers or the CLR host.
// Bridge.AssemblyInfo's InternalsVisibleTo exposes that logic (Key, MapTypeName, BuildExposedFieldsJson,
// FindExposedField/ReadExposedField, TryConvertFieldValue) here so it is covered directly instead of
// through a real script attach, which would need a compiled user assembly and a running CLR host.
public class BridgeFieldMarshallingTests
{
  // A plain object (not a ScriptBase subclass) is enough: BuildExposedFieldsJson/FindExposedField only
  // reflect over the instance's own fields, so this avoids needing ScriptBase.initComponents (which
  // constructs Transform/RigidBody/Camera/PlayerInput wrappers - safe to construct, but unnecessary here).
  private class SampleFields
  {
    [ExposeToEditor("Speed")]
    public float speed = 3.5f;

    [ExposeToEditor]
    public int count = 7;

    [ExposeToEditor("Enabled")]
    public bool enabled = true;

    [ExposeToEditor("Offset")]
    public Vector3 offset = new(1f, 2f, 3f);

    [ExposeToEditor("Label")]
    public string label = "hello";

    // Not [ExposeToEditor]: must never appear in the exposed-fields JSON or be reachable by name.
    public float notExposed = 99f;

    // [ExposeToEditor] but of an unsupported type (MapTypeName has no case for double): must be skipped
    // by BuildExposedFieldsJson even though the attribute is present.
    [ExposeToEditor("Unsupported")]
    public double unsupported = 1.0;
  }

  [Theory]
  [InlineData(typeof(float), "float")]
  [InlineData(typeof(int), "int")]
  [InlineData(typeof(bool), "bool")]
  [InlineData(typeof(string), "string")]
  [InlineData(typeof(Vector3), "vector3")]
  public void MapTypeName_MapsEverySupportedType(System.Type clrType, string expected)
  {
    Assert.Equal(expected, Bridge.MapTypeName(clrType));
  }

  [Fact]
  public void MapTypeName_ReturnsNullForAnUnsupportedType()
  {
    // Positive control is MapTypeName_MapsEverySupportedType above: the mapped types round-trip, an
    // arbitrary unmapped one (double) does not.
    Assert.Null(Bridge.MapTypeName(typeof(double)));
  }

  [Fact]
  public void Key_JoinsUuidAndClassNameWithUnderscore()
  {
    Assert.Equal("abc-123_PlayerScript", Bridge.Key("abc-123", "PlayerScript"));
  }

  [Fact]
  public void BuildExposedFieldsJson_ListsOnlySupportedExposedFields()
  {
    var json = Bridge.BuildExposedFieldsJson(new SampleFields());

    using var doc = JsonDocument.Parse(json);
    var root = doc.RootElement;

    Assert.Equal(JsonValueKind.Array, root.ValueKind);

    var names = new System.Collections.Generic.List<string>();
    foreach (var element in root.EnumerateArray())
    {
      names.Add(element.GetProperty("name").GetString()!);
    }

    // Positive control: every supported, attributed field is present...
    Assert.Contains("speed", names);
    Assert.Contains("count", names);
    Assert.Contains("enabled", names);
    Assert.Contains("offset", names);
    Assert.Contains("label", names);

    // ...while a field with no [ExposeToEditor] attribute, and one whose type MapTypeName does not cover,
    // are both left out.
    Assert.DoesNotContain("notExposed", names);
    Assert.DoesNotContain("unsupported", names);
    Assert.Equal(5, names.Count);
  }

  [Fact]
  public void BuildExposedFieldsJson_ReportsDisplayNameAndType()
  {
    var json = Bridge.BuildExposedFieldsJson(new SampleFields());
    using var doc = JsonDocument.Parse(json);

    JsonElement? speed = null;
    JsonElement? count = null;
    foreach (var element in doc.RootElement.EnumerateArray())
    {
      var name = element.GetProperty("name").GetString();
      if (name == "speed")
      {
        speed = element;
      }
      if (name == "count")
      {
        count = element;
      }
    }

    Assert.NotNull(speed);
    Assert.Equal("Speed", speed!.Value.GetProperty("displayName").GetString());
    Assert.Equal("float", speed.Value.GetProperty("type").GetString());

    // A bare [ExposeToEditor] gives no label, so the field's own name is reported instead.
    Assert.NotNull(count);
    Assert.Equal("count", count!.Value.GetProperty("displayName").GetString());
    Assert.Equal("int", count.Value.GetProperty("type").GetString());
  }

  private class PrefabFields
  {
    [ExposeToEditor("Prefab")]
    [PrefabReference]
    public string prefab = "";

    [ExposeToEditor("Model")]
    [ModelReference]
    public string model = "";

    [ExposeToEditor("Texture")]
    [TextureReference]
    public string texture = "";

    [ExposeToEditor("Effect")]
    [ParticleEffectReference]
    public string effect = "";

    [ExposeToEditor("Sound")]
    [AudioReference]
    public string sound = "";

    [ExposeToEditor("Label")]
    public string label = "";

    [ExposeToEditor("Amount")]
    [TextureReference]
    public float amount = 1f;
  }

  [Fact]
  public void BuildExposedFieldsJson_ReportsAssetOnlyForAnAssetReferenceString()
  {
    using var doc = JsonDocument.Parse(Bridge.BuildExposedFieldsJson(new PrefabFields()));

    var byName = new System.Collections.Generic.Dictionary<string, JsonElement>();
    foreach (var element in doc.RootElement.EnumerateArray())
    {
      byName[element.GetProperty("name").GetString()!] = element;
    }

    Assert.Equal("prefab", byName["prefab"].GetProperty("asset").GetString());
    Assert.Equal("model", byName["model"].GetProperty("asset").GetString());
    Assert.Equal("texture", byName["texture"].GetProperty("asset").GetString());
    Assert.Equal("particleEffect", byName["effect"].GetProperty("asset").GetString());
    Assert.Equal("audio", byName["sound"].GetProperty("asset").GetString());
    Assert.Equal("string", byName["prefab"].GetProperty("type").GetString());
    Assert.Equal("Prefab", byName["prefab"].GetProperty("displayName").GetString());
    Assert.False(byName["label"].TryGetProperty("asset", out _));
    Assert.False(byName["amount"].TryGetProperty("asset", out _));
    Assert.Equal("float", byName["amount"].GetProperty("type").GetString());
  }

  [Fact]
  public void AssetReferenceAttributes_NameTheirAssetKind()
  {
    Assert.Equal("prefab", new PrefabReferenceAttribute().Asset);
    Assert.Equal("model", new ModelReferenceAttribute().Asset);
    Assert.Equal("texture", new TextureReferenceAttribute().Asset);
    Assert.Equal("particleEffect", new ParticleEffectReferenceAttribute().Asset);
    Assert.Equal("audio", new AudioReferenceAttribute().Asset);
    Assert.Equal("physicsMaterial", new PhysicsMaterialReferenceAttribute().Asset);
    Assert.Equal("animationClip", new AnimationClipReferenceAttribute().Asset);
  }

  [Fact]
  public void BuildExposedFieldsJson_TheCollectibleSoundIsAnAudioReference()
  {
    using var doc = JsonDocument.Parse(Bridge.BuildExposedFieldsJson(new Collectible()));

    var assets = new System.Collections.Generic.List<string>();
    foreach (var element in doc.RootElement.EnumerateArray())
    {
      if (element.GetProperty("name").GetString() == "m_sound")
      {
        assets.Add(element.GetProperty("asset").GetString()!);
      }
    }

    Assert.Equal(new[] { "audio" }, assets);
  }

  private class ColorFields
  {
    [ExposeToEditor("Tint")]
    [Color]
    public Vector3 tint = Vector3.One;

    [ExposeToEditor("Axis")]
    public Vector3 axis = Vector3.UnitY;

    [ExposeToEditor("Amount")]
    [Color]
    public float amount = 1f;
  }

  [Fact]
  public void BuildExposedFieldsJson_ReportsColorOnlyForAMarkedVector3()
  {
    using var doc = JsonDocument.Parse(Bridge.BuildExposedFieldsJson(new ColorFields()));

    var byName = new System.Collections.Generic.Dictionary<string, JsonElement>();
    foreach (var element in doc.RootElement.EnumerateArray())
    {
      byName[element.GetProperty("name").GetString()!] = element;
    }

    Assert.True(byName["tint"].GetProperty("color").GetBoolean());
    Assert.Equal("vector3", byName["tint"].GetProperty("type").GetString());
    Assert.False(byName["axis"].TryGetProperty("color", out _));
    Assert.False(byName["amount"].TryGetProperty("color", out _));
  }

  private class DescribedBase
  {
    [ExposeToEditor]
    [Range(0.5f, 3.5f)]
    [Tooltip("Inherited")]
    private int m_steps = 2;

    public int Steps => m_steps;
  }

  private class DescribedFields : DescribedBase
  {
    [ExposeToEditor]
    [Range(-1.5f, 2f)]
    [Tooltip("Units per second")]
    [Header("Movement")]
    [FormerName("pace")]
    [FormerName("")]
    [FormerName("rate")]
    public float speed = 1f;

    [ExposeToEditor]
    [HideInInspector]
    public float secret = 5f;

    [ExposeToEditor]
    [Range(0f, 1f)]
    [Tooltip("")]
    [Header("")]
    [FormerName("")]
    public string label = "";

    [ExposeToEditor]
    [Range(2f, 1f)]
    public float inverted = 0f;

    [ExposeToEditor]
    [Range(0f, float.PositiveInfinity)]
    public float endless = 0f;

    [ExposeToEditor]
    [Range(1.2f, 1.8f)]
    public int narrow = 0;

    [ExposeToEditor]
    [Range(0f, 1e10f)]
    public int wide = 0;
  }

  private static System.Collections.Generic.Dictionary<string, JsonElement> Described(object instance)
  {
    using var doc = JsonDocument.Parse(Bridge.BuildExposedFieldsJson(instance));
    var byName = new System.Collections.Generic.Dictionary<string, JsonElement>();
    foreach (var element in doc.RootElement.EnumerateArray())
    {
      byName[element.GetProperty("name").GetString()!] = element.Clone();
    }

    return byName;
  }

  [Fact]
  public void BuildExposedFieldsJson_ReportsTheDescribingAttributes()
  {
    var byName = Described(new DescribedFields());
    var speed = byName["speed"];

    Assert.Equal(-1.5f, speed.GetProperty("min").GetSingle());
    Assert.Equal(2f, speed.GetProperty("max").GetSingle());
    Assert.Equal("Units per second", speed.GetProperty("tooltip").GetString());
    Assert.Equal("Movement", speed.GetProperty("header").GetString());
    Assert.Equal("[\"pace\",\"rate\"]", speed.GetProperty("formerNames").GetRawText());
    Assert.True(byName["secret"].GetProperty("hidden").GetBoolean());

    // Inherited and private, with an int range rounded inwards.
    Assert.Equal("1", byName["m_steps"].GetProperty("min").GetRawText());
    Assert.Equal("3", byName["m_steps"].GetProperty("max").GetRawText());
    Assert.Equal("Inherited", byName["m_steps"].GetProperty("tooltip").GetString());
  }

  [Fact]
  public void BuildExposedFieldsJson_LeavesOutWhatDoesNotApply()
  {
    var byName = Described(new DescribedFields());
    Assert.True(byName["speed"].TryGetProperty("min", out _));

    foreach (var name in new[] { "label", "inverted", "endless", "narrow", "wide" })
    {
      foreach (var key in new[] { "min", "max", "tooltip", "header", "hidden", "formerNames" })
      {
        Assert.False(byName[name].TryGetProperty(key, out _), $"{name} has {key}");
      }
    }
  }

  [Fact]
  public void AHiddenFieldIsStillReadAndSettable()
  {
    var field = Bridge.FindExposedField(new DescribedFields(), "secret");

    Assert.NotNull(field);
    Assert.Equal(5f, Bridge.ReadExposedField(new DescribedFields(), "secret"));
  }

  [Fact]
  public void FindExposedField_FindsAnAttributedFieldByName()
  {
    var field = Bridge.FindExposedField(new SampleFields(), "speed");

    Assert.NotNull(field);
    Assert.Equal(typeof(float), field!.FieldType);
  }

  [Fact]
  public void FindExposedField_RefusesAFieldWithNoAttribute()
  {
    // Positive control is FindExposedField_FindsAnAttributedFieldByName above: an attributed field of the
    // same instance is found, an unattributed one by name is not, even though it exists on the type.
    Assert.Null(Bridge.FindExposedField(new SampleFields(), "notExposed"));
  }

  [Fact]
  public void FindExposedField_RefusesAnUnknownFieldName()
  {
    Assert.Null(Bridge.FindExposedField(new SampleFields(), "doesNotExist"));
  }

  [Fact]
  public void ReadExposedField_ReadsTheCurrentValue()
  {
    var instance = new SampleFields { speed = 9.25f };

    Assert.Equal(9.25f, Bridge.ReadExposedField(instance, "speed"));
    Assert.Equal(new Vector3(1f, 2f, 3f), Bridge.ReadExposedField(instance, "offset"));
  }

  [Fact]
  public void ReadExposedField_ReturnsNullForAFieldWithNoAttribute()
  {
    // Positive control is ReadExposedField_ReadsTheCurrentValue above.
    Assert.Null(Bridge.ReadExposedField(new SampleFields(), "notExposed"));
  }

  [Fact]
  public void TryConvertFieldValue_AssignsAMatchingStructTypeDirectly()
  {
    var ok = Bridge.TryConvertFieldValue(typeof(Vector3), new Vector3(4f, 5f, 6f), out var converted);

    Assert.True(ok);
    Assert.Equal(new Vector3(4f, 5f, 6f), converted);
  }

  [Fact]
  public void TryConvertFieldValue_ConvertsBetweenConvertibleTypes()
  {
    // Exercises the widening conversion the native side relies on when a whole number arrives for a
    // float field, the same path setFieldFloat feeds through.
    var ok = Bridge.TryConvertFieldValue(typeof(float), 3, out var converted);

    Assert.True(ok);
    Assert.Equal(3f, converted);
  }

  [Fact]
  public void TryConvertFieldValue_RefusesAMismatchedTypeInsteadOfThrowing()
  {
    // Positive control is TryConvertFieldValue_ConvertsBetweenConvertibleTypes above: a genuinely
    // convertible pair succeeds, a struct that Convert.ChangeType cannot coerce (Vector3 into a float
    // field) is refused cleanly rather than throwing InvalidCastException out of the caller.
    var ok = Bridge.TryConvertFieldValue(typeof(float), new Vector3(1f, 2f, 3f), out var converted);

    Assert.False(ok);
    Assert.Null(converted);
  }

  private class NullStringField
  {
    [ExposeToEditor("Label")]
    public string? label;
  }

  private static string ReadAndFree(System.IntPtr ptr)
  {
    var text = System.Runtime.InteropServices.Marshal.PtrToStringUTF8(ptr)!;
    System.Runtime.InteropServices.Marshal.FreeCoTaskMem(ptr);
    return text;
  }

  [Fact]
  public void StringFieldToCoTaskMem_CarriesTheCurrentValueAsUtf8()
  {
    var instance = new SampleFields { label = "caf\u00e9 player" };

    var text = ReadAndFree(Bridge.StringFieldToCoTaskMem(Bridge.ReadExposedField(instance, "label")));

    Assert.Equal("caf\u00e9 player", text);
  }

  [Fact]
  public void StringFieldToCoTaskMem_ReadsANullStringFieldAsEmpty()
  {
    // Positive control is StringFieldToCoTaskMem_CarriesTheCurrentValueAsUtf8 above.
    var instance = new NullStringField();

    var text = ReadAndFree(Bridge.StringFieldToCoTaskMem(Bridge.ReadExposedField(instance, "label")));

    Assert.Equal("", text);
  }

  [Fact]
  public void TryConvertFieldValue_AssignsAStringToAStringField()
  {
    var ok = Bridge.TryConvertFieldValue(typeof(string), "Player 1", out var converted);

    Assert.True(ok);
    Assert.Equal("Player 1", converted);
  }

  [Fact]
  public void TryConvertFieldValue_RefusesANumberForAStringField()
  {
    // Positive control is TryConvertFieldValue_AssignsAStringToAStringField above: Convert.ChangeType
    // would otherwise turn 5 into "5".
    var ok = Bridge.TryConvertFieldValue(typeof(string), 5, out var converted);

    Assert.False(ok);
    Assert.Null(converted);
  }

  [Fact]
  public void TryConvertFieldValue_RefusesAStringForANumericField()
  {
    // Positive control is TryConvertFieldValue_ConvertsBetweenConvertibleTypes above: ChangeType
    // would otherwise parse "5" into an int.
    var ok = Bridge.TryConvertFieldValue(typeof(int), "5", out var converted);

    Assert.False(ok);
    Assert.Null(converted);
  }

  [Fact]
  public void TryConvertFieldValue_RefusesAValueThatDoesNotFitTheFieldType()
  {
    // Positive control is TryConvertFieldValue_ConvertsBetweenConvertibleTypes above: a float that fits
    // an int converts, and ChangeType throws OverflowException for these rather than InvalidCastException.
    Assert.True(Bridge.TryConvertFieldValue(typeof(int), 12f, out var fits));
    Assert.Equal(12, fits);

    Assert.False(Bridge.TryConvertFieldValue(typeof(int), 1e10f, out var tooBig));
    Assert.Null(tooBig);

    Assert.False(Bridge.TryConvertFieldValue(typeof(int), float.NaN, out var notANumber));
    Assert.Null(notANumber);
  }
}
