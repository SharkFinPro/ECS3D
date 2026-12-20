using System;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public enum UpdateCheckStatus
{
    NotAPackage,
    NoFeed,
    NoPackageForPlatform,
    UpToDate,
    Available,
    Skipped,
    Failed,
}

public sealed record UpdateOffer(UpdateChannel Channel, string Tag, string Version, string InstalledTag, ManifestPackage Package);

public sealed record UpdateCheckResult(UpdateCheckStatus Status, UpdateOffer? Offer, string? Error)
{
    public static UpdateCheckResult Of(UpdateCheckStatus status) => new(status, null, null);

    public static UpdateCheckResult Of(UpdateCheckStatus status, UpdateOffer offer) => new(status, offer, null);

    public static UpdateCheckResult Failure(string error) => new(UpdateCheckStatus.Failed, null, error);
}

// Decides whether the feed's newest build is an update for the installed package.
public sealed class UpdateChecker
{
    private readonly Func<UpdateChannel, IUpdateFeed?> _feeds;
    private readonly string? _platform;

    public UpdateChecker(Func<UpdateChannel, IUpdateFeed?> feeds, string? platform)
    {
        _feeds = feeds;
        _platform = platform;
    }

    public async Task<UpdateCheckResult> CheckAsync(InstalledBuild? installed, UpdateChannel channel, string? skippedTag,
        CancellationToken cancellationToken)
    {
        if (installed is null)
        {
            return UpdateCheckResult.Of(UpdateCheckStatus.NotAPackage);
        }

        if (_platform is null)
        {
            return UpdateCheckResult.Of(UpdateCheckStatus.NoPackageForPlatform);
        }

        var feed = _feeds(channel);
        if (feed is null)
        {
            return UpdateCheckResult.Of(UpdateCheckStatus.NoFeed);
        }

        try
        {
            var latest = await feed.LatestAsync(cancellationToken).ConfigureAwait(false);
            return latest is null ? UpdateCheckResult.Of(UpdateCheckStatus.UpToDate) : Decide(channel, feed, latest, installed, skippedTag);
        }
        catch (UpdateFeedException ex)
        {
            return UpdateCheckResult.Failure(ex.Message);
        }
    }

    private UpdateCheckResult Decide(UpdateChannel channel, IUpdateFeed feed, FeedRelease latest, InstalledBuild installed, string? skippedTag)
    {
        if (!latest.Manifest.Platforms.TryGetValue(_platform!, out var package))
        {
            return UpdateCheckResult.Of(UpdateCheckStatus.NoPackageForPlatform);
        }

        var sameChannel = installed.Channel == UpdateChannels.Key(channel);
        var isUpdate = sameChannel ? feed.IsNewer(latest.Tag, installed.Tag) : latest.Tag != installed.Tag;
        if (!isUpdate)
        {
            return UpdateCheckResult.Of(UpdateCheckStatus.UpToDate);
        }

        var offer = new UpdateOffer(channel, latest.Tag, latest.Version, installed.Tag, package);
        return UpdateCheckResult.Of(latest.Tag == skippedTag ? UpdateCheckStatus.Skipped : UpdateCheckStatus.Available, offer);
    }
}