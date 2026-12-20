using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace ECS3DLauncher.Services;

// Records a swap in flight so an interrupted one can be undone. "out" means the install folder is being
// emptied into Displaced; "in" means Source is being moved into it. Paths are stored relative to the update
// folder, so the journal stays valid if the install folder is moved.
internal sealed record UpdateJournal(string Phase, string Source, string Displaced)
{
    public const string OutPhase = "out";
    public const string InPhase = "in";

    public string ToJson(string updateRoot) => new JsonObject
    {
        ["phase"] = Phase,
        ["source"] = Path.GetRelativePath(updateRoot, Source).Replace('\\', '/'),
        ["displaced"] = Path.GetRelativePath(updateRoot, Displaced).Replace('\\', '/'),
    }.ToJsonString();

    // Anything that does not parse, or names a path outside the update folder, is not trusted.
    public static UpdateJournal? TryParse(string text, string updateRoot, HostOs os)
    {
        JsonObject? root;
        try
        {
            root = JsonNode.Parse(text) as JsonObject;
        }
        catch (JsonException)
        {
            return null;
        }

        string? phase = ReadString(root, "phase");
        if (phase is not (OutPhase or InPhase))
        {
            return null;
        }

        string? source = Resolve(ReadString(root, "source"), updateRoot, os);
        string? displaced = Resolve(ReadString(root, "displaced"), updateRoot, os);
        return source is null || displaced is null ? null : new UpdateJournal(phase, source, displaced);
    }

    // A repeated key surfaces as ArgumentException only when the object is first read.
    private static string? ReadString(JsonObject? root, string key)
    {
        try
        {
            return root?[key] is JsonValue value && value.TryGetValue(out string? text) ? text : null;
        }
        catch (ArgumentException)
        {
            return null;
        }
    }

    private static string? Resolve(string? relative, string updateRoot, HostOs os)
    {
        if (string.IsNullOrEmpty(relative) || Path.IsPathRooted(relative))
        {
            return null;
        }

        string full = Path.GetFullPath(Path.Combine(updateRoot, relative));
        return UpdatePaths.IsInside(updateRoot, full, os) ? full : null;
    }
}