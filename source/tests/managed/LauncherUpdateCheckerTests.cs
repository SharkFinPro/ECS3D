using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateCheckerTests
{
  private const string Platform = "linux-x64";
  private const string Latest = ManifestSamples.Tag;

  private static UpdateChecker Checker(FakeUpdateFeed? feed, string? platform = Platform) =>
    new(_ => feed, platform);

  private static FakeUpdateFeed Feed(string tag = Latest) => new(UpdateChannel.Nightly, UpdateSamples.Release(tag));

  private static Task<UpdateCheckResult> Check(UpdateChecker checker, InstalledBuild? installed, string? skipped = null) =>
    checker.CheckAsync(installed, UpdateChannel.Nightly, skipped, CancellationToken.None);

  [Fact]
  public async Task Offers_a_newer_build()
  {
    var result = await Check(Checker(Feed()), UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.Available, result.Status);
    Assert.Equal(Latest, result.Offer!.Tag);
    Assert.Equal("nightly-20261218.5", result.Offer.InstalledTag);
    Assert.Equal(UpdateChannel.Nightly, result.Offer.Channel);
    Assert.Equal(ManifestSamples.Manifest().Platforms[Platform], result.Offer.Package);
    Assert.Null(result.Error);
  }

  [Fact]
  public async Task Reports_the_same_build_as_up_to_date()
  {
    var result = await Check(Checker(Feed()), UpdateSamples.Installed(Latest));
    Assert.Equal(UpdateCheckStatus.UpToDate, result.Status);
    Assert.Null(result.Offer);
  }

  [Fact]
  public async Task Reports_an_older_feed_build_as_up_to_date()
  {
    var result = await Check(Checker(Feed("nightly-20261219.26")), UpdateSamples.Installed("nightly-20261220.1"));
    Assert.Equal(UpdateCheckStatus.UpToDate, result.Status);
  }

  [Fact]
  public async Task Reports_a_feed_without_releases_as_up_to_date()
  {
    var result = await Check(Checker(new FakeUpdateFeed(UpdateChannel.Nightly, null)), UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.UpToDate, result.Status);
  }

  [Fact]
  public async Task Offers_the_latest_build_when_switching_channels_even_if_it_is_older()
  {
    var feed = Feed("nightly-20261219.26");
    var result = await Check(Checker(feed), UpdateSamples.Installed("stable-99", "stable"));
    Assert.Equal(UpdateCheckStatus.Available, result.Status);
    Assert.Equal("stable-99", result.Offer!.InstalledTag);
  }

  [Fact]
  public async Task Reports_a_different_channel_with_the_same_tag_as_up_to_date()
  {
    var result = await Check(Checker(Feed()), UpdateSamples.Installed(Latest, "stable"));
    Assert.Equal(UpdateCheckStatus.UpToDate, result.Status);
  }

  [Fact]
  public async Task Skips_the_tag_the_user_declined_but_still_fills_the_offer()
  {
    var installed = UpdateSamples.Installed("nightly-20261218.5");
    var skipped = await Check(Checker(Feed()), installed, Latest);
    Assert.Equal(UpdateCheckStatus.Skipped, skipped.Status);
    Assert.Equal(Latest, skipped.Offer!.Tag);

    var other = await Check(Checker(Feed()), installed, "nightly-20261217.1");
    Assert.Equal(UpdateCheckStatus.Available, other.Status);
  }

  [Fact]
  public async Task Reports_no_package_when_the_manifest_lacks_the_platform()
  {
    var result = await Check(Checker(Feed(), "macos-arm64"), UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.NoPackageForPlatform, result.Status);
  }

  [Fact]
  public async Task Does_not_call_the_feed_without_an_installed_build()
  {
    var feed = Feed();
    var result = await Check(Checker(feed), null);
    Assert.Equal(UpdateCheckStatus.NotAPackage, result.Status);
    Assert.Equal(0, feed.LatestCalls);
  }

  [Fact]
  public async Task Does_not_call_the_feed_on_an_unsupported_platform()
  {
    var feed = Feed();
    var result = await Check(Checker(feed, null), UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.NoPackageForPlatform, result.Status);
    Assert.Equal(0, feed.LatestCalls);
  }

  [Fact]
  public async Task Reports_no_feed_for_a_channel_without_one()
  {
    var result = await Check(Checker(null), UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.NoFeed, result.Status);
  }

  [Fact]
  public async Task Judges_by_the_requested_channel_not_the_one_the_feed_reports()
  {
    var feed = new FakeUpdateFeed(UpdateChannel.Stable, UpdateSamples.Release(Latest));
    var result = await Check(Checker(feed), UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.Available, result.Status);
    Assert.Equal(UpdateChannel.Nightly, result.Offer!.Channel);

    var same = await Check(Checker(feed), UpdateSamples.Installed(Latest));
    Assert.Equal(UpdateCheckStatus.UpToDate, same.Status);
  }

  [Fact]
  public async Task Reports_a_real_feed_failure_as_failed()
  {
    var http = new FakeUpdateHttp();
    http.Fail("https://api.github.com/repos/SharkFinPro/ECS3D/releases?per_page=30", new UpdateFeedException("offline"));
    var checker = new UpdateChecker(channel => UpdateFeeds.For(channel, http), Platform);
    var result = await Check(checker, UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.Failed, result.Status);
    Assert.Equal("offline", result.Error);
  }

  [Fact]
  public async Task Reports_a_real_feed_with_a_duplicate_key_list_as_failed()
  {
    var http = new FakeUpdateHttp();
    http.Respond("https://api.github.com/repos/SharkFinPro/ECS3D/releases?per_page=30", """[{"tag_name":"a","tag_name":"b"}]""");
    var checker = new UpdateChecker(channel => UpdateFeeds.For(channel, http), Platform);
    var result = await Check(checker, UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.Failed, result.Status);
  }

  [Fact]
  public async Task Reports_a_feed_failure_with_its_message()
  {
    var feed = Feed();
    feed.Failure = new UpdateFeedException("The release list could not be read: offline");
    var result = await Check(Checker(feed), UpdateSamples.Installed("nightly-20261218.5"));
    Assert.Equal(UpdateCheckStatus.Failed, result.Status);
    Assert.Equal("The release list could not be read: offline", result.Error);
    Assert.Null(result.Offer);
  }

  [Fact]
  public async Task Lets_the_callers_cancellation_through()
  {
    using var cancelled = new CancellationTokenSource();
    await cancelled.CancelAsync();
    await Assert.ThrowsAnyAsync<System.OperationCanceledException>(() =>
      Checker(Feed()).CheckAsync(UpdateSamples.Installed("nightly-20261218.5"), UpdateChannel.Nightly, null, cancelled.Token));
  }
}