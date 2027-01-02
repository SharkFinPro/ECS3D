using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace ScriptBridge;

// Small structs: a [Serializable] struct or class as an object of its public single-value fields. Structs do not
// nest.
internal static class ScriptFieldComposite
{
    internal static string? TypeName(Type type) => IsStruct(type) ? "struct" : null;

    internal static bool IsComposite(Type type) => TypeName(type) != null && Bridge.SingleTypeName(type) == null;

    // The fields of a struct that the editor shows; the others are left as they are.
    internal static FieldInfo[] Members(Type type) =>
        type.GetFields(BindingFlags.Instance | BindingFlags.Public)
            .Where(f => Bridge.SingleTypeName(f.FieldType) != null)
            .DistinctBy(f => f.Name)
            .ToArray();

    private static bool IsStruct(Type type) =>
        Bridge.SingleTypeName(type) == null && !type.IsEnum && !type.IsPrimitive && !type.IsGenericType &&
        !type.IsAbstract &&
        type.IsDefined(typeof(SerializableAttribute), false) &&
        (type.IsValueType || type.GetConstructor(Type.EmptyTypes) != null) && Members(type).Length > 0;

    // A null object reads as its default values.
    internal static JsonNode? ToNode(Type type, object? value)
    {
        if (Bridge.SingleTypeName(type) != null)
        {
            return SingleNode(type, value);
        }

        var source = value ?? Activator.CreateInstance(type);
        return new JsonObject(Members(type).Select(
            m => KeyValuePair.Create(m.Name, ToNode(m.FieldType, m.GetValue(source)))));
    }

    // Floats are widened to double: the editor compares values exactly, so a shortened one would not match.
    private static JsonNode? SingleNode(Type type, object? value) => value switch
    {
        float number => float.IsFinite(number) ? JsonValue.Create((double)number) : null,
        int number => JsonValue.Create(number),
        bool flag => JsonValue.Create(flag),
        Vector3 v => new JsonArray(SingleNode(typeof(float), v.X), SingleNode(typeof(float), v.Y),
                                   SingleNode(typeof(float), v.Z)),
        Vector2 or Enum => JsonNode.Parse(ScriptFieldJson.ToJson(type, value)),
        _ => JsonValue.Create(value as string ?? "")
    };

    // Builds a new value, so that a refused member leaves the live one whole.
    internal static bool TryRead(Type type, JsonElement json, object? live, out object? value,
                                 Action<string>? skipped = null) =>
        Bridge.SingleTypeName(type) == null
            ? TryReadStruct(type, json, live, out value, skipped)
            : TryReadSingle(type, json, out value);

    private static bool TryReadStruct(Type type, JsonElement json, object? live, out object? value,
                                      Action<string>? skipped)
    {
        value = null;
        if (json.ValueKind != JsonValueKind.Object)
        {
            return false;
        }

        var result = Clone(live) ?? Activator.CreateInstance(type)!;
        var members = Members(type);
        foreach (var member in members)
        {
            if (!TryFindMember(json, member, members, out var property))
            {
                continue;
            }

            var current = member.GetValue(result);
            if (TryReadNonFinite(member.FieldType, property, current, out var read) ||
                TryRead(member.FieldType, property, current, out read))
            {
                member.SetValue(result, read);
            }
            else if (skipped == null)
            {
                return false;
            }
            else
            {
                skipped($".{member.Name}");
            }
        }

        value = result;
        return true;
    }

    // A NaN or infinite number is written as null. Read back, each such number keeps what the live value has there.
    internal static bool TryReadNonFinite(Type type, JsonElement json, object? live, out object? value)
    {
        if (type == typeof(float))
        {
            value = live ?? 0f;
            return json.ValueKind == JsonValueKind.Null;
        }

        return TryReadNonFiniteVector(type, json, live, out value);
    }

    private static bool TryReadNonFiniteVector(Type type, JsonElement json, object? live, out object? value)
    {
        value = null;
        var size = type == typeof(Vector2) ? 2 : type == typeof(Vector3) ? 3 : 0;
        if (size == 0 || !HasNullPart(json, size))
        {
            return false;
        }

        var parts = Parts(live);
        for (var i = 0; i < size; i++)
        {
            if (json[i].ValueKind != JsonValueKind.Null && !ScriptFieldJson.TryReadFloat(json[i], out parts[i]))
            {
                return false;
            }
        }

        value = size == 2 ? new Vector2(parts[0], parts[1]) : new Vector3(parts[0], parts[1], parts[2]);
        return true;
    }

    private static bool HasNullPart(JsonElement json, int size) =>
        json.ValueKind == JsonValueKind.Array && json.GetArrayLength() == size &&
        json.EnumerateArray().Any(part => part.ValueKind == JsonValueKind.Null);

    private static float[] Parts(object? vector) => vector switch
    {
        Vector2 v => new[] { v.X, v.Y },
        Vector3 v => new[] { v.X, v.Y, v.Z },
        _ => new float[3]
    };

    // The member's own name, else the first former name that is not another member's current one.
    private static bool TryFindMember(JsonElement json, FieldInfo member, FieldInfo[] members, out JsonElement found)
    {
        if (json.TryGetProperty(member.Name, out found))
        {
            return true;
        }

        foreach (var former in member.GetCustomAttributes<FormerNameAttribute>())
        {
            if (!string.IsNullOrEmpty(former.Name) && members.All(m => m.Name != former.Name) &&
                json.TryGetProperty(former.Name, out found))
            {
                return true;
            }
        }

        return false;
    }

    private static bool TryReadSingle(Type type, JsonElement json, out object? value)
    {
        value = null;
        if (type == typeof(float))
        {
            var read = ScriptFieldJson.TryReadFloat(json, out var number);
            value = number;
            return read;
        }

        if (type == typeof(int))
        {
            var number = 0;
            var read = json.ValueKind == JsonValueKind.Number && json.TryGetInt32(out number);
            value = number;
            return read;
        }

        if (type == typeof(bool))
        {
            value = json.ValueKind == JsonValueKind.True;
            return json.ValueKind is JsonValueKind.True or JsonValueKind.False;
        }

        if (type == typeof(string))
        {
            value = json.ValueKind == JsonValueKind.String ? json.GetString() : null;
            return value != null;
        }

        return type == typeof(Vector3)
            ? TryReadVector3(json, out value)
            : ScriptFieldJson.TryFromJson(type, json, out value);
    }

    private static bool TryReadVector3(JsonElement json, out object? value)
    {
        value = null;
        if (json.ValueKind != JsonValueKind.Array || json.GetArrayLength() != 3 ||
            !ScriptFieldJson.TryReadFloat(json[0], out var x) || !ScriptFieldJson.TryReadFloat(json[1], out var y) ||
            !ScriptFieldJson.TryReadFloat(json[2], out var z))
        {
            return false;
        }

        value = new Vector3(x, y, z);
        return true;
    }

    internal static bool IsUnchanged(Type type, object? live, object? value) =>
        IsComposite(type) && ScriptFieldJson.ToJson(type, live) == ScriptFieldJson.ToJson(type, value);

    // A struct that can be changed without changing the original; other values as they are.
    internal static object? Copy(Type type, object? value) => IsComposite(type) ? Clone(value) : value;

    private static object? Clone(object? value) =>
        value == null
            ? null
            : typeof(object).GetMethod("MemberwiseClone", BindingFlags.Instance | BindingFlags.NonPublic)!
                .Invoke(value, null);
}
