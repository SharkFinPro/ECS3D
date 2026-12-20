using System;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;

namespace ECS3DManagedTests;

internal sealed class FakeUpdateFeed(UpdateChannel channel, FeedRelease? latest) : IUpdateFeed
{
  public FeedRelease? Latest { get; set; } = latest;

  public int LatestCalls { get; private set; }

  public Exception? Failure { get; set; }

  public UpdateChannel Channel => channel;

  public Task<FeedRelease?> LatestAsync(CancellationToken cancellationToken)
  {
    LatestCalls++;
    cancellationToken.ThrowIfCancellationRequested();
    return Failure is null ? Task.FromResult(Latest) : throw Failure;
  }

  public bool IsNewer(string candidateTag, string installedTag) =>
    string.CompareOrdinal(candidateTag, installedTag) > 0;
}

internal static class UpdateSamples
{
  public static FeedRelease Release(string tag) => new(tag, "0.1.0+" + tag, ManifestSamples.Manifest(tag));

  public static InstalledBuild Installed(string tag, string channel = "nightly") =>
    new("ECS3D", channel, "0.1.0", tag, "linux-x64", ManifestSamples.Commit);
}