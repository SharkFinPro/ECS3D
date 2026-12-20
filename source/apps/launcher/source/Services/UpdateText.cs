using System.Collections.Generic;
using System.Globalization;

namespace ECS3DLauncher.Services;

// The plain-English wording of the update flow.
public static class UpdateText
{
    public static string RestartNeeded => "Close and reopen the launcher to finish updating.";

    private const double BytesPerMegabyte = 1024.0 * 1024.0;

    // "Cannot update while a game is being hosted."
    public static string Held(string reason, string action) => $"Cannot {action} while {reason}.";

    // "nightly 2026-12-19 #26" for a nightly tag, the tag itself for any other.
    public static string Build(string tag)
    {
        if (!NightlyBuildId.TryParseTag(tag, out var id))
        {
            return tag;
        }

        var date = string.Create(CultureInfo.InvariantCulture, $"{id.Date / 10000:D4}-{id.Date / 100 % 100:D2}-{id.Date % 100:D2}");
        return string.Create(CultureInfo.InvariantCulture, $"nightly {date} #{id.Run}");
    }

    // What the Settings section says about the answer of a check.
    public static string CheckStatus(UpdateCheckResult result, bool manual, string channelName, string developmentText)
    {
        var channel = channelName.ToLowerInvariant();
        return result.Status switch
        {
            UpdateCheckStatus.Available => $"{Build(result.Offer!.Tag)} is available.",
            UpdateCheckStatus.Skipped when manual => $"{Build(result.Offer!.Tag)} is available.",
            UpdateCheckStatus.Skipped => $"Skipped {Build(result.Offer!.Tag)} - Check now shows it again.",
            UpdateCheckStatus.UpToDate => $"You have the newest {channel}.",
            UpdateCheckStatus.NotAPackage => developmentText,
            UpdateCheckStatus.NoPackageForPlatform => $"No {channel} package exists for this computer.",
            UpdateCheckStatus.NoFeed => $"There are no {channel} updates yet.",
            _ => "Could not check for updates: " + result.Error,
        };
    }

    public static string Progress(DownloadProgress progress)
    {
        if (progress.Total > 0 && progress.Received >= progress.Total)
        {
            return "Installing...";
        }

        return string.Create(
            CultureInfo.InvariantCulture,
            $"Downloading {progress.Received / BytesPerMegabyte:F1} of {progress.Total / BytesPerMegabyte:F1} MB");
    }

    // "Close 1 editor and 2 game windows to update."
    public static string Blocked(EngineProcessCounts running, string action)
    {
        var parts = new List<string>();
        Add(parts, running.Editors, "editor", "editors");
        Add(parts, running.Clients, "game window", "game windows");
        Add(parts, running.Servers, "server", "servers");
        var list = parts.Count <= 1
            ? string.Concat(parts)
            : string.Join(", ", parts.GetRange(0, parts.Count - 1)) + " and " + parts[^1];
        return $"Close {list} to {action}.";
    }

    private static void Add(List<string> parts, int count, string one, string many)
    {
        if (count > 0)
        {
            parts.Add(string.Create(CultureInfo.InvariantCulture, $"{count} {(count == 1 ? one : many)}"));
        }
    }
}
