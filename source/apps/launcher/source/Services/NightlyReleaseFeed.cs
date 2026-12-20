using System;
using System.Collections.Generic;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public sealed class NightlyReleaseFeed : IUpdateFeed
{
    public static string DefaultRepository => "SharkFinPro/ECS3D";

    private const string ManifestAsset = "manifest.json";

    private readonly IUpdateHttp _http;
    private readonly string _repository;

    public NightlyReleaseFeed(IUpdateHttp http)
        : this(http, DefaultRepository)
    {
    }

    public NightlyReleaseFeed(IUpdateHttp http, string repository)
    {
        _http = http;
        _repository = repository;
    }

    public UpdateChannel Channel => UpdateChannel.Nightly;

    public async Task<FeedRelease?> LatestAsync(CancellationToken cancellationToken)
    {
        var listUri = new Uri($"https://api.github.com/repos/{_repository}/releases?per_page=30");
        var releases = ParseList(await _http.GetStringAsync(listUri, cancellationToken).ConfigureAwait(false));
        if (Newest(releases) is not { } newest)
        {
            return null;
        }

        var (latest, release) = newest;

        var manifestUri = FindManifestUri(release, latest.Tag);
        var text = await _http.GetStringAsync(manifestUri, cancellationToken).ConfigureAwait(false);
        var manifest = ReleaseManifestParser.Parse(text);
        if (manifest.Tag != latest.Tag || manifest.Channel != UpdateChannels.Key(Channel))
        {
            throw new UpdateFeedException(
                $"The manifest of release {latest.Tag} describes {manifest.Channel} build {manifest.Tag} instead.");
        }

        CheckPackageUrls(manifest);

        return new FeedRelease(manifest.Tag, manifest.Version, manifest);
    }

    private static (NightlyBuildId Id, JsonObject Release)? Newest(JsonArray releases)
    {
        (NightlyBuildId Id, JsonObject Release)? best = null;
        foreach (var node in releases)
        {
            if (node is JsonObject release && IsPublishedNightly(release, out var id) && (best is null || id > best.Value.Id))
            {
                best = (id, release);
            }
        }

        return best;
    }

    public bool IsNewer(string candidateTag, string installedTag)
    {
        if (!NightlyBuildId.TryParseTag(candidateTag, out var candidate))
        {
            return false;
        }

        return !NightlyBuildId.TryParseTag(installedTag, out var installed) || candidate > installed;
    }

    private static JsonArray ParseList(string json)
    {
        try
        {
            return StrictJson.Parse(json) as JsonArray
                ?? throw new UpdateFeedException("The release list could not be read: it is not a JSON array.");
        }
        catch (Exception ex) when (ex is JsonException or ArgumentException)
        {
            throw new UpdateFeedException($"The release list could not be read: {ex.Message}", ex);
        }
    }

    private static bool IsPublishedNightly(JsonObject release, out NightlyBuildId id)
    {
        id = default;
        return Flag(release, "draft") is false
            && Flag(release, "prerelease") is true
            && Text(release, "tag_name") is { } tag
            && NightlyBuildId.TryParseTag(tag, out id);
    }

    private void CheckPackageUrls(ReleaseManifest manifest)
    {
        var prefix = $"/{_repository}/releases/download/{manifest.Tag}/";
        foreach (var (platform, package) in manifest.Platforms)
        {
            if (!package.Url.AbsolutePath.StartsWith(prefix, StringComparison.Ordinal))
            {
                throw new UpdateFeedException(
                    $"The manifest of release {manifest.Tag} links the {platform} package outside that release.");
            }
        }
    }

    private static Uri FindManifestUri(JsonObject release, string tag)
    {
        var links = new List<JsonObject>();
        if (release["assets"] is JsonArray assets)
        {
            foreach (var asset in assets)
            {
                if (asset is JsonObject entry && Text(entry, "name") == ManifestAsset)
                {
                    links.Add(entry);
                }
            }
        }

        if (links.Count == 0)
        {
            throw new UpdateFeedException($"Release {tag} has no {ManifestAsset} to read.");
        }

        if (links.Count > 1)
        {
            throw new UpdateFeedException($"Release {tag} has more than one {ManifestAsset}.");
        }

        if (Uri.TryCreate(Text(links[0], "browser_download_url"), UriKind.Absolute, out var uri)
            && GitHubDownloadUrl.IsAcceptable(uri))
        {
            return uri;
        }

        throw new UpdateFeedException($"The link to the {ManifestAsset} of release {tag} is not usable.");
    }

    private static bool? Flag(JsonObject node, string name) =>
        node[name] is JsonValue value && value.TryGetValue<bool>(out var flag) ? flag : null;

    private static string? Text(JsonObject node, string name) =>
        node[name] is JsonValue value && value.TryGetValue<string>(out var text) ? text : null;
}