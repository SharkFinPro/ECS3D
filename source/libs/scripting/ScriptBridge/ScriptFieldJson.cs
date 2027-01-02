using System;
using System.Globalization;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Text.Json;

namespace ScriptBridge;

// The field kinds that cross to the native side as JSON: a Vector2 as [x, y], an enum as its member name, and
// lists and structs (see ScriptFieldComposite).
internal static class ScriptFieldJson
{
    // The members in declared order. Empty for a type that is not a supported enum: a [Flags] one holds
    // combinations that no single member names. Of names that share a value, only the one it reads back as is listed,
    // or an edit to the other would not match what is read and could not be undone.
    internal static string[] EnumOptions(Type type) =>
        type.IsEnum && !type.IsDefined(typeof(FlagsAttribute), false)
            ? type.GetFields(BindingFlags.Public | BindingFlags.Static)
                .Select(f => f.Name)
                .Where(name => name == Enum.GetName(type, Enum.Parse(type, name)))
                .ToArray()
            : Array.Empty<string>();

    internal static string ToJson(Type type, object? value)
    {
        if (value is Vector2 vector)
        {
            return JsonSerializer.Serialize(new[] { Widen(vector.X), Widen(vector.Y) });
        }

        // A value with no member is sent as its number, so that it is shown and can be written back.
        if (value is Enum member)
        {
            return JsonSerializer.Serialize(Enum.GetName(type, member) ?? member.ToString("D"));
        }

        return ScriptFieldComposite.IsComposite(type)
            ? JsonSerializer.Serialize(ScriptFieldComposite.ToNode(type, value))
            : "null";
    }

    // A list or struct is read over the live value, which keeps what the text leaves out.
    // With skipped, a part of a list or struct that does not fit is reported to it and keeps its default.
    internal static bool TryFromText(Type type, string text, out object? value, object? live = null,
                                     Action<string>? skipped = null)
    {
        try
        {
            using var document = JsonDocument.Parse(text);
            if (ScriptFieldComposite.IsComposite(type))
            {
                return ScriptFieldComposite.TryRead(type, document.RootElement, live, out value, skipped);
            }

            // Only a vector with a part that is not finite gets past the first: a top-level float is not JSON.
            return ScriptFieldComposite.TryReadNonFinite(type, document.RootElement, live, out value) ||
                   TryFromJson(type, document.RootElement, out value);
        }
        catch (JsonException)
        {
            value = null;
            return false;
        }
    }

    internal static bool TryFromJson(Type type, JsonElement json, out object? value)
    {
        value = null;
        if (type == typeof(Vector2))
        {
            return TryReadVector2(json, out value);
        }

        return EnumOptions(type).Length > 0 && TryReadEnum(type, json, out value);
    }

    // A double, as the editor writes a float: undo compares exactly, and a float's own shortest text parses to another
    // double. JSON has no NaN or infinity; null is refused on the way back.
    private static double? Widen(float number) => float.IsFinite(number) ? number : null;

    private static bool TryReadVector2(JsonElement json, out object? value)
    {
        value = null;
        if (json.ValueKind != JsonValueKind.Array || json.GetArrayLength() != 2 ||
            !TryReadFloat(json[0], out var x) || !TryReadFloat(json[1], out var y))
        {
            return false;
        }

        value = new Vector2(x, y);
        return true;
    }

    internal static bool TryReadFloat(JsonElement json, out float number)
    {
        number = 0;
        return json.ValueKind == JsonValueKind.Number && json.TryGetSingle(out number) && float.IsFinite(number);
    }

    private static bool TryReadEnum(Type type, JsonElement json, out object? value)
    {
        value = null;
        if (json.ValueKind != JsonValueKind.String)
        {
            return false;
        }

        var text = json.GetString()!;
        // Any name, one that is not listed included.
        if (Enum.IsDefined(type, text))
        {
            value = Enum.Parse(type, text);
            return true;
        }

        try
        {
            var number = Convert.ChangeType(text, Enum.GetUnderlyingType(type), CultureInfo.InvariantCulture);
            value = Enum.ToObject(type, number);
            return true;
        }
        catch (Exception ex) when (ex is FormatException or OverflowException)
        {
            return false;
        }
    }
}
