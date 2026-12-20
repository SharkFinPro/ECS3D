using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public sealed record FeedRelease(string Tag, string Version, ReleaseManifest Manifest);

public interface IUpdateFeed
{
    UpdateChannel Channel { get; }

    // The newest release of this feed, or null when it has none.
    Task<FeedRelease?> LatestAsync(CancellationToken cancellationToken);

    // Each feed owns its ordering because SemVer ignores the +nightly build metadata.
    bool IsNewer(string candidateTag, string installedTag);
}