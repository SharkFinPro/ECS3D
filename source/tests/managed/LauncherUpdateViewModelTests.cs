using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shell;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateViewModelTests : IDisposable
{
  private readonly UpdateFlow _flow = new();
  private readonly LauncherRig _launcher = new();
  private readonly List<SettingsUpdate> _applied = [];
  private readonly List<LaunchNotice> _notices = [];
  private readonly List<(PromptRequest Request, Action<bool> Answer)> _questions = [];

  public void Dispose() => _flow.Dispose();

  private UpdateViewModel Model(UpdateCoordinator coordinator, SettingsEditor editor) =>
    new(coordinator, editor, _applied.Add, action => action(), _notices.Add, (request, answer) => _questions.Add((request, answer)), () => null);

  // A packaged launcher with a newer build on offer, checked once.
  private async Task<(UpdateViewModel Model, UpdateOffer Offer, FakeUpdateFeed Feed)> Offered(bool checkNow = true)
  {
    var offer = _flow.Offer();
    var feed = _flow.Feed(offer);
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(feed: feed, editor: editor), editor);
    if (checkNow)
    {
      await model.CheckNowAsync();
    }

    return (model, offer, feed);
  }

  private static async Task Eventually(Func<bool> condition)
  {
    for (var i = 0; i < 200 && !condition(); i++)
    {
      await Task.Delay(10);
    }

    Assert.True(condition());
  }

  [Fact]
  public async Task TheBannerNamesTheNewAndTheInstalledBuild()
  {
    var (model, _, _) = await Offered(checkNow: false);
    Assert.False(model.HasBanner);
    Assert.Equal("", model.BannerText);

    await model.CheckNowAsync();

    Assert.True(model.HasBanner);
    Assert.Equal("ECS3D nightly 2026-12-19 #26 is available. You have nightly 2026-12-18 #5.", model.BannerText);
    Assert.True(model.UpdateCommand.CanExecute(null));
    Assert.True(model.CanOfferUpdate);
  }

  [Fact]
  public void ProgressAndBlockedTextArePlainEnglish()
  {
    Assert.Equal("Downloading 12.3 of 33.5 MB", UpdateText.Progress(new DownloadProgress(12897484, 35127296)));
    Assert.Equal("Installing...", UpdateText.Progress(new DownloadProgress(35127296, 35127296)));
    Assert.Equal("Close 1 editor and 2 game windows to update.", UpdateText.Blocked(new EngineProcessCounts(1, 2, 0), "update"));
    Assert.Equal("Close 1 server to roll back.", UpdateText.Blocked(new EngineProcessCounts(0, 0, 1), "roll back"));
    Assert.Equal(
      "Close 2 editors, 1 game window and 3 servers to update.",
      UpdateText.Blocked(new EngineProcessCounts(2, 1, 3), "update"));
    Assert.Equal("nightly 2026-12-19 #26", UpdateText.Build("nightly-20261219.26"));
    Assert.Equal("custom-tag", UpdateText.Build("custom-tag"));
  }

  [Fact]
  public async Task AnUpdateShowsProgressThenRestarts()
  {
    var (model, _, _) = await Offered();
    var fractions = new List<double>();
    model.PropertyChanged += (_, args) =>
    {
      if (args.PropertyName == nameof(UpdateViewModel.ProgressFraction))
      {
        fractions.Add(model.ProgressFraction);
      }
    };

    await model.UpdateAsync();

    Assert.Equal("--updated-from " + UpdateFlow.OldTag, Assert.Single(_flow.Relaunches));
    Assert.True(model.IsBusy);
    Assert.False(model.IsRestartNeeded);
    Assert.Equal("Restarting...", model.ProgressText);
    Assert.Contains(1.0, fractions);
    Assert.Equal("new-a", _flow.Rig.Current()["a.txt"]);
  }

  [Fact]
  public async Task RunningAppsBlockTheUpdateUntilTheyCloseAndTryAgainSucceeds()
  {
    var (model, _, _) = await Offered();
    _flow.Running = [_flow.RunningEntry("ECS3DEditor"), _flow.RunningEntry("ECS3DClient"), _flow.RunningEntry("ECS3DClient")];

    await model.UpdateAsync();

    Assert.Equal("Close 1 editor and 2 game windows to update.", model.BlockedText);
    Assert.True(model.IsBlocked);
    Assert.False(model.IsBusy);
    Assert.False(model.CanOfferUpdate);
    Assert.True(model.RetryCommand.CanExecute(null));
    Assert.Empty(_flow.Relaunches);
    Assert.Empty(_flow.Http.Requests);

    _flow.Running = [];
    await model.UpdateAsync();

    Assert.Null(model.BlockedText);
    Assert.Single(_flow.Relaunches);
  }

  [Fact]
  public async Task LaterHidesTheBannerUntilTheNextLaunchOrACheckNow()
  {
    var (model, _, feed) = await Offered();

    model.LaterCommand.Execute(null);

    Assert.False(model.HasBanner);
    Assert.Empty(_flow.Skipped);
    Assert.Equal(1, feed.LatestCalls);

    var restarted = Model(_flow.Coordinator(feed: feed, editor: _launcher.NewEditor()), _launcher.NewEditor());
    await restarted.CheckNowAsync();
    Assert.True(restarted.HasBanner);

    await model.CheckNowAsync();
    Assert.True(model.HasBanner);
  }

  [Fact]
  public async Task SkipStoresTheTagAndCheckNowShowsTheSkippedOfferAgain()
  {
    var (model, offer, _) = await Offered();

    model.SkipCommand.Execute(null);

    Assert.Equal(offer.Tag, Assert.Single(_flow.Skipped));
    Assert.True(Assert.Single(_applied).Saved);
    Assert.False(model.HasBanner);
    Assert.Equal("Skipped nightly 2026-12-19 #26 - Check now shows it again.", model.StatusText);

    await model.CheckNowAsync();

    Assert.True(model.HasBanner);
    Assert.Equal("nightly 2026-12-19 #26 is available.", model.StatusText);
  }

  [Fact]
  public async Task AnAutomaticCheckLeavesASkippedOfferHidden()
  {
    var skipped = await AutomaticCheckShows(skippedTag: UpdateFlow.NewTag);
    var control = await AutomaticCheckShows(skippedTag: null);

    Assert.False(skipped.HasBanner);
    Assert.Equal("Skipped nightly 2026-12-19 #26 - Check now shows it again.", skipped.StatusText);
    Assert.True(control.HasBanner);
    Assert.Equal("nightly 2026-12-19 #26 is available.", control.StatusText);
  }

  private async Task<UpdateViewModel> AutomaticCheckShows(string? skippedTag)
  {
    var editor = new LauncherRig().NewEditor();
    editor.SetSkippedUpdate(skippedTag);
    var feed = _flow.Feed(_flow.Offer());
    var model = Model(_flow.Coordinator(feed: feed, editor: editor), editor);
    var delay = new FakeDelays();
    model.Delay = delay.Wait;

    model.StartAutomaticChecks();
    delay.Complete(0);
    await Eventually(() => feed.LatestCalls == 1 && !model.StatusText.StartsWith("Checking"));
    model.Stop();
    return model;
  }
  [Fact]
  public async Task CancelStopsTheDownloadAndKeepsTheBanner()
  {
    var (model, _, _) = await Offered();
    _flow.Http.OnRead = () => model.CancelCommand.Execute(null);

    await model.UpdateAsync();

    Assert.False(model.IsBusy);
    Assert.True(model.HasBanner);
    Assert.Empty(_flow.Relaunches);
    Assert.Empty(_notices);
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task AFailedUpdateIsReportedOnTheToastAndCanBeRetried()
  {
    var offer = _flow.Offer(sha: new string('a', 64));
    var editor = _launcher.NewEditor();
    var feed = _flow.Feed(offer);
    var model = Model(_flow.Coordinator(feed: feed, editor: editor), editor);
    await model.CheckNowAsync();

    await model.UpdateAsync();

    Assert.Equal(1, feed.LatestCalls);
    Assert.Contains("checksum", Assert.Single(_notices).Message);
    Assert.False(model.IsBusy);
    Assert.True(model.UpdateCommand.CanExecute(null));
  }

  [Fact]
  public void TheChannelListShowsStableDisabled()
  {
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(editor: editor), editor);

    Assert.Equal(["Nightly", "Stable (coming later)"], model.Channels.Select(channel => channel.Label));
    Assert.Equal([true, false], model.Channels.Select(channel => channel.IsEnabled));
    Assert.Equal(UpdateChannel.Nightly, model.SelectedChannel.Channel);

    model.SelectedChannel = model.Channels[1];

    Assert.Equal(UpdateChannel.Nightly, editor.Current.UpdateChannel);
    Assert.Empty(_applied);
  }

  [Fact]
  public async Task SelectingAChannelSavesItAndChecks()
  {
    var editor = _launcher.NewEditor();
    editor.SetUpdateChannel(UpdateChannel.Stable);
    var feed = _flow.Feed(_flow.Offer());
    var model = Model(_flow.Coordinator(feed: feed, editor: editor), editor);
    Assert.Equal(UpdateChannel.Stable, model.SelectedChannel.Channel);

    model.SelectedChannel = model.Channels[0];

    await Eventually(() => feed.LatestCalls == 1 && model.HasBanner);
    Assert.Equal(UpdateChannel.Nightly, editor.Current.UpdateChannel);
    Assert.Equal("nightly", (string)_launcher.Saved()!["updates"]!["channel"]!);
    Assert.Single(_applied);
  }

  [Fact]
  public void TheAutomaticCheckSettingIsSaved()
  {
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(editor: editor), editor);
    Assert.True(model.CheckAutomatically);

    model.CheckAutomatically = false;

    Assert.False(editor.Current.CheckForUpdates);
    Assert.False((bool)_launcher.Saved()!["updates"]!["checkAutomatically"]!);
  }

  [Fact]
  public async Task CheckNowReportsWhatItFound()
  {
    var editor = _launcher.NewEditor();
    var upToDate = Model(_flow.Coordinator(UpdateFlow.NewTag, editor: editor), editor);
    var development = Model(_flow.Coordinator(packaged: false, editor: editor), editor);
    var otherPlatform = Model(_flow.Coordinator(editor: editor, platform: "macos-arm64"), editor);
    var failing = new FakeUpdateFeed(UpdateChannel.Nightly, null) { Failure = new UpdateFeedException("offline") };
    var failed = Model(_flow.Coordinator(feed: failing, editor: editor), editor);

    Assert.Equal("Updates are available only in a downloaded package; this is a development build.", development.StatusText);
    await upToDate.CheckNowAsync();
    await development.CheckNowAsync();
    await otherPlatform.CheckNowAsync();
    await failed.CheckNowAsync();

    Assert.Equal("You have the newest nightly.", upToDate.StatusText);
    Assert.Equal("Updates are available only in a downloaded package; this is a development build.", development.StatusText);
    Assert.Equal("No nightly package exists for this computer.", otherPlatform.StatusText);
    Assert.Equal("Could not check for updates: offline", failed.StatusText);
    Assert.False(upToDate.HasBanner);
  }

  [Fact]
  public void TheInstalledBuildIsShown()
  {
    var editor = _launcher.NewEditor();

    Assert.Equal("nightly 2026-12-18 #5 (version 0.1.0)", Model(_flow.Coordinator(editor: editor), editor).InstalledText);
    Assert.Equal("Development build", Model(_flow.Coordinator(packaged: false, editor: editor), editor).InstalledText);
  }

  [Fact]
  public async Task RollBackIsOfferedOnlyWhenAPreviousBuildIsKeptAndAsksFirst()
  {
    var editor = _launcher.NewEditor();
    Assert.False(Model(_flow.Coordinator(editor: editor), editor).HasRollBack);

    _flow.Rig.InstallFirst();
    var model = Model(_flow.Coordinator(UpdateFlow.NewTag, editor: editor), editor);

    Assert.True(model.HasRollBack);
    Assert.Equal("Roll back to nightly 2026-12-18 #5", model.RollBackText);
    Assert.False(Model(_flow.Coordinator(packaged: false, editor: editor), editor).HasRollBack);

    model.RollBackCommand.Execute(null);
    var (request, answer) = Assert.Single(_questions);
    Assert.Equal("Roll back", request.ConfirmLabel);
    Assert.Contains("nightly 2026-12-18 #5", request.Message);
    answer(false);
    Assert.Empty(_flow.Relaunches);

    answer(true);
    await Eventually(() => _flow.Relaunches.Count == 1);
    Assert.Equal("--rolled-back-from " + UpdateFlow.NewTag, Assert.Single(_flow.Relaunches));
    Assert.Equal("old-a", _flow.Rig.Current()["a.txt"]);
    Assert.Equal(UpdateFlow.NewTag, editor.Current.SkippedUpdate);
  }

  [Fact]
  public async Task ARollBackBlockedByRunningAppsIsReportedOnTheToast()
  {
    _flow.Rig.InstallFirst();
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(UpdateFlow.NewTag, editor: editor), editor);
    _flow.Running = [_flow.RunningEntry("ECS3DServer")];

    model.RollBackCommand.Execute(null);
    _questions[0].Answer(true);
    await Eventually(() => _notices.Count == 1 && !model.IsBusy);

    Assert.Equal("Close 1 server to roll back.", Assert.Single(_notices).Message);
    Assert.Empty(_flow.Relaunches);
    Assert.False(model.IsBusy);
  }

  [Fact]
  public async Task AutomaticChecksRunShortlyAfterStartupAndThenEveryTwelveHours()
  {
    var feed = _flow.Feed(_flow.Offer());
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(feed: feed, editor: editor), editor);
    var delay = new FakeDelays();
    model.Delay = delay.Wait;

    model.StartAutomaticChecks();
    Assert.Equal([UpdateViewModel.StartupDelay], delay.Spans);
    Assert.Equal(0, feed.LatestCalls);

    delay.Complete(0);
    await Eventually(() => feed.LatestCalls == 1 && delay.Spans.Count == 2);
    Assert.Equal(TimeSpan.FromHours(12), delay.Spans[1]);

    model.CheckAutomatically = false;
    delay.Complete(1);
    await Eventually(() => delay.Spans.Count == 3);
    Assert.Equal(1, feed.LatestCalls);

    model.CheckAutomatically = true;
    delay.Complete(2);
    await Eventually(() => feed.LatestCalls == 2);
    model.Stop();
  }

  [Fact]
  public void ADevelopmentBuildNeverStartsAutomaticChecks()
  {
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(packaged: false, editor: editor), editor);
    var delay = new FakeDelays();
    model.Delay = delay.Wait;

    model.StartAutomaticChecks();

    Assert.Empty(delay.Spans);
  }

  [Fact]
  public async Task ChecksAndUpdatesNeverOverlap()
  {
    var offer = _flow.Offer();
    var blocking = new BlockingUpdateFeed(_flow.Feed(offer).Latest);
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(feed: blocking, editor: editor), editor);

    var first = model.CheckNowAsync();
    await Eventually(() => blocking.LatestCalls == 1);
    await model.CheckNowAsync();
    await model.UpdateAsync();

    Assert.Equal(1, blocking.LatestCalls);
    Assert.False(model.CheckNowCommand.CanExecute(null));
    Assert.Empty(_flow.Http.Requests);

    blocking.Release();
    await first;

    Assert.True(model.CheckNowCommand.CanExecute(null));
    Assert.True(model.HasBanner);
    await model.UpdateAsync();
    Assert.Single(_flow.Relaunches);
  }
}

internal sealed class FakeDelays
{
  private readonly List<TaskCompletionSource> _pending = [];

  public List<TimeSpan> Spans { get; } = [];

  public Task Wait(TimeSpan span, CancellationToken token)
  {
    var source = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    token.Register(() => source.TrySetCanceled(token));
    Spans.Add(span);
    _pending.Add(source);
    return source.Task;
  }

  public void Complete(int index) => _pending[index].SetResult();
}
