using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace ECS3DLauncher.Services;

// The build.json a release package carries in its root, naming the exact build the launcher belongs to.
public sealed record InstalledBuild(string Name, string Channel, string Version, string Tag, string Platform, string Commit)
{
    public static string FileName => "build.json";

    // Null when the package has no build.json (a development build) or the file cannot be understood.
    public static InstalledBuild? Read(IFileSystem fileSystem, ILauncherLog log, string directory)
    {
        var path = Path.Combine(directory, FileName);
        try
        {
            if (!fileSystem.FileExists(path))
            {
                return null;
            }

            var root = JsonNode.Parse(fileSystem.ReadAllText(path));
            if (root is not JsonObject obj)
            {
                return Reject(log, path, "it is not a JSON object");
            }

            string[] values = new string[Fields.Length];
            for (var i = 0; i < Fields.Length; i++)
            {
                var text = StringField(obj, Fields[i]);
                if (string.IsNullOrEmpty(text))
                {
                    return Reject(log, path, $"field '{Fields[i]}' must be a non-empty string");
                }

                values[i] = text;
            }

            return new InstalledBuild(values[0], values[1], values[2], values[3], values[4], values[5]);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or ArgumentException)
        {
            return Reject(log, path, ex.Message);
        }
    }

    private static readonly string[] Fields = ["name", "channel", "version", "tag", "platform", "commit"];

    private static string? StringField(JsonObject obj, string name) =>
        obj.TryGetPropertyValue(name, out var node) && node is JsonValue value && value.TryGetValue<string>(out var text)
            ? text
            : null;

    private static InstalledBuild? Reject(ILauncherLog log, string path, string reason)
    {
        log.Warn($"Ignoring {path}: {reason}");
        return null;
    }
}