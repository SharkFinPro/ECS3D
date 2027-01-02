using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json;

namespace ScriptBridge;

// Finds which element of the live list each element of a written one is, so that what the Inspector does not show
// moves with it.
internal static class ScriptListMatch
{
    // The live index each written element takes over, or null for a new one. Equal content wins, at the same index
    // first; an element with no equal takes the one at its index, if that is left: an edit in place.
    internal static int?[] Sources(string[] live, string[] written)
    {
        var sources = new int?[written.Length];
        var used = new bool[live.Length];
        ClaimSameIndex(sources, used, i => live[i] == written[i]);

        var free = Enumerable.Range(0, live.Length).Where(i => !used[i])
            .GroupBy(i => live[i])
            .ToDictionary(group => group.Key, group => new Queue<int>(group));
        for (var i = 0; i < written.Length; i++)
        {
            if (sources[i] == null && free.TryGetValue(written[i], out var equal) && equal.Count > 0)
            {
                sources[i] = equal.Dequeue();
                used[sources[i]!.Value] = true;
            }
        }

        ClaimSameIndex(sources, used, _ => true);
        return sources;
    }

    private static void ClaimSameIndex(int?[] sources, bool[] used, Func<int, bool> takes)
    {
        for (var i = 0; i < Math.Min(sources.Length, used.Length); i++)
        {
            if (sources[i] == null && !used[i] && takes(i))
            {
                sources[i] = i;
                used[i] = true;
            }
        }
    }

    // The content of a value, however its members are ordered or its numbers written.
    internal static string Key(JsonElement json) => json.ValueKind switch
    {
        JsonValueKind.Object => "{" + string.Join(",", json.EnumerateObject()
            .OrderBy(member => member.Name, StringComparer.Ordinal)
            .Select(member => JsonSerializer.Serialize(member.Name) + ":" + Key(member.Value))) + "}",
        JsonValueKind.Array => "[" + string.Join(",", json.EnumerateArray().Select(Key)) + "]",
        JsonValueKind.Number => json.GetDouble().ToString("R", CultureInfo.InvariantCulture),
        JsonValueKind.String => JsonSerializer.Serialize(json.GetString()),
        _ => json.GetRawText()
    };
}
