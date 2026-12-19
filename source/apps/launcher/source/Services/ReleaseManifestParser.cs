using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace ECS3DLauncher.Services;

// Reads a release's manifest.json (schema 1). Every defect surfaces as an UpdateFeedException.
public static class ReleaseManifestParser
{
    private const int SupportedSchema = 1;
    private const int Sha256Length = 64;

    public static ReleaseManifest Parse(string json)
    {
        var root = ParseRoot(json);
        var schema = IntegerField(root, "schema");
        if (schema != SupportedSchema)
        {
            throw Problem(schema is null ? "the manifest has no schema number" : $"unsupported manifest schema {schema}");
        }

        var channel = TextField(root, "channel");
        var version = TextField(root, "version");
        var tag = TextField(root, "tag");
        var commit = TextField(root, "commit");
        if (root["platforms"] is not JsonObject platforms)
        {
            throw Problem("field 'platforms' must be an object");
        }

        var packages = new Dictionary<string, ManifestPackage>(StringComparer.Ordinal);
        foreach (var (name, node) in platforms)
        {
            packages[name] = ReadPackage(name, node as JsonObject
                ?? throw Problem($"platform '{name}' must be an object"));
        }

        return new ReleaseManifest(SupportedSchema, channel, version, tag, commit, packages);
    }

    private static JsonObject ParseRoot(string json)
    {
        try
        {
            return StrictJson.Parse(json) as JsonObject ?? throw Problem("the manifest is not a JSON object");
        }
        catch (Exception ex) when (ex is JsonException or ArgumentException)
        {
            throw new UpdateFeedException($"The release manifest could not be read: it is not valid JSON ({ex.Message})", ex);
        }
    }

    private static ManifestPackage ReadPackage(string platform, JsonObject node)
    {
        var file = TextField(node, "file", platform);
        CheckFileName(file, platform);

        var url = ReadUrl(TextField(node, "url", platform), platform);
        if (!string.Equals(url.Segments[^1], file, StringComparison.Ordinal))
        {
            throw Problem($"platform '{platform}' has a url that does not end in its file name");
        }

        var sha256 = TextField(node, "sha256", platform);
        if (sha256.Length != Sha256Length || !IsHex(sha256))
        {
            throw Problem($"platform '{platform}' has a sha256 that is not 64 hex characters");
        }

        var size = IntegerField(node, "size");
        if (size is null or <= 0)
        {
            throw Problem($"platform '{platform}' has a size that is not a positive integer");
        }

        return new ManifestPackage(file, url, sha256.ToLowerInvariant(), size.Value);
    }

    private static void CheckFileName(string file, string platform)
    {
        if (file.Contains('/') || file.Contains('\\'))
        {
            throw Problem($"platform '{platform}' has a file name with a path in it");
        }

        if (file is "." or ".."
            || file.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0
            || file.Contains(':')
            || file[^1] is '.' or ' '
            || file != Path.GetFileName(file))
        {
            throw Problem($"platform '{platform}' has an unsafe file name");
        }
    }

    private static Uri ReadUrl(string text, string platform)
    {
        if (!Uri.TryCreate(text, UriKind.Absolute, out var url) || !GitHubDownloadUrl.IsAcceptable(url))
        {
            throw Problem($"platform '{platform}' has a url that is not a plain https github.com address");
        }

        return url;
    }

    private static bool IsHex(string text)
    {
        foreach (var c in text)
        {
            if (!char.IsAsciiHexDigit(c))
            {
                return false;
            }
        }

        return true;
    }

    private static string TextField(JsonObject node, string name, string? platform = null)
    {
        if (node[name] is JsonValue value && value.TryGetValue<string>(out var text) && text.Length > 0)
        {
            return text;
        }

        var owner = platform is null ? "" : $" of platform '{platform}'";
        throw Problem($"field '{name}'{owner} must be a non-empty string");
    }

    private static long? IntegerField(JsonObject node, string name) =>
        node[name] is JsonValue value && value.TryGetValue<long>(out var number) ? number : null;

    private static UpdateFeedException Problem(string reason) =>
        new($"The release manifest is not usable: {reason}.");
}