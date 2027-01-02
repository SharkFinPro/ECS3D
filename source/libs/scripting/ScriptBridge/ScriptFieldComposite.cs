using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace ScriptBridge;

// Lists and small structs: a T[] or List<T> as a JSON array, a [Serializable] struct or class as an object of its
// public single-value fields. Neither nests in itself, and a struct holds no list.
internal static class ScriptFieldComposite
{
    // Matches maxScriptListElements on the native side.
    internal const int MaxElements = 1024;

    internal static string? TypeName(Type type)
    {
        if (ElementType(type) is { } element)
        {
            return Bridge.SingleTypeName(element) != null || IsStruct(element) ? "list" : null;
        }

        return IsStruct(type) ? "struct" : null;
    }

    internal static bool IsComposite(Type type) => TypeName(type) != null && Bridge.SingleTypeName(type) == null;

    internal static Type? ElementType(Type type)
    {
        if (type.IsSZArray)
        {
            return type.GetElementType();
        }

        return type.IsGenericType && type.GetGenericTypeDefinition() == typeof(List<>)
            ? type.GetGenericArguments()[0]
            : null;
    }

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

    // A null list reads as empty and a null object as its default values.
    internal static JsonNode? ToNode(Type type, object? value)
    {
        if (ElementType(type) is { } element)
        {
            var items = (value as IEnumerable)?.Cast<object?>() ?? Enumerable.Empty<object?>();
            return new JsonArray(items.Select(item => ToNode(element, item)).ToArray());
        }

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

    // Builds a new value, so that a refused element leaves the live one whole.
    internal static bool TryRead(Type type, JsonElement json, object? live, out object? value,
                                 Action<string>? skipped = null)
    {
        if (ElementType(type) is { } element)
        {
            return TryReadList(type, element, json, live as IList, out value, skipped);
        }

        return Bridge.SingleTypeName(type) == null
            ? TryReadStruct(type, json, live, out value, skipped)
            : TryReadSingle(type, json, out value);
    }

    private static bool TryReadList(Type type, Type element, JsonElement json, IList? live, out object? value,
                                    Action<string>? skipped)
    {
        value = null;
        if (json.ValueKind != JsonValueKind.Array || json.GetArrayLength() > MaxElements)
        {
            return false;
        }

        var items = Array.CreateInstance(element, json.GetArrayLength());
        var sources = ScriptListMatch.Sources(
            live?.Cast<object?>().Select(item => Key(element, item)).ToArray() ?? Array.Empty<string>(),
            json.EnumerateArray().Select(ScriptListMatch.Key).ToArray());
        for (var i = 0; i < items.Length; i++)
        {
            var current = sources[i] is { } source ? live![source] : null;
            if (!TryReadElement(element, json[i], current, out var item, Within(skipped, $"[{i}]")))
            {
                return false;
            }

            items.SetValue(item, i);
        }

        value = type.IsArray ? items : Activator.CreateInstance(type, new object[] { items });
        return true;
    }

    private static bool TryReadElement(Type element, JsonElement json, object? current, out object? item,
                                       Action<string>? skipped)
    {
        if (TryReadNonFinite(element, json, current, out item) ||
            TryRead(element, json, current, out item, skipped))
        {
            return true;
        }

        item = current ?? (element == typeof(string) ? "" : Activator.CreateInstance(element));
        skipped?.Invoke("");
        return skipped != null;
    }

    private static Action<string>? Within(Action<string>? skipped, string prefix) =>
        skipped == null ? null : part => skipped(prefix + part);

    private static string Key(Type element, object? item) =>
        ScriptListMatch.Key(JsonSerializer.SerializeToElement(ToNode(element, item)));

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

    // A list or struct that can be changed without changing the original; other values as they are.
    internal static object? Copy(Type type, object? value)
    {
        if (value == null || !IsComposite(type))
        {
            return value;
        }

        if (ElementType(type) is not { } element)
        {
            return Clone(value);
        }

        var source = (IList)value;
        var items = Array.CreateInstance(element, source.Count);
        for (var i = 0; i < items.Length; i++)
        {
            items.SetValue(Copy(element, source[i]), i);
        }

        return type.IsArray ? items : Activator.CreateInstance(type, new object[] { items });
    }

    private static object? Clone(object? value) =>
        value == null
            ? null
            : typeof(object).GetMethod("MemberwiseClone", BindingFlags.Instance | BindingFlags.NonPublic)!
                .Invoke(value, null);
}
