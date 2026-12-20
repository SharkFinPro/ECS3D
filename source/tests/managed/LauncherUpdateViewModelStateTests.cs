using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shell;
using Xunit;

namespace ECS3DManagedTests;

// The update view model's terminal and in-flight states: a restart that never happened, work that overlaps a
// channel change, offers that outlive a failed check, and what holds an update back.
public class LauncherUpdateViewModelStateTests : IDisposable
{
  private readonly UpdateFlow _flow = new();
  private readonly LauncherRig _launcher = new();
  private readonly List<SettingsUpdate> _applied = [];
  private readonly List<LaunchNotice> _notices = [];
  private readonly List<(PromptRequest Request, Action<bool> Answer)> _questions = [];
  private string? _hold;

  public void Dispose() => _flow.Dispose();

  private UpdateViewModel Model(UpdateCoordinator coordinator, SettingsEditor editor) =>
    new(
      coordinator, editor, _applied.Add, action => action(), _notices.Add,
      (request, answer) => _questions.Add((request, answer)), () => _hold);

  private static async Task Eventually(Func<bool> condition)
  {
    for (var i = 0; i < 300 && !condition(); i++)
    {
      await Task.Delay(10);
    }

    Assert.True(condition());
  }

  private (UpdateViewModel Model, FakeUpdateFeed Feed, SettingsEditor Editor) Packaged(
    Action<IReadOnlyList<string>>? relaunch = null, string? sha = null)
  {
    var feed = _flow.Feed(_flow.Offer(sha: sha));
    var editor = _launcher.NewEditor();
    return (Model(_flow.Coordinator(feed: feed, editor: editor, relaunch: relaunch), editor), feed, editor);
  }

  [Fact]
  public async Task AFailedRestartLeavesATerminalStateThatOffersNothing()
  {
    var (model, feed, _) = Packaged(_ => throw new InvalidOperationException("no launcher"));
    await model.CheckNowAsync();
    Assert.True(model.UpdateCommand.CanExecute(null));
    Assert.True(model.CheckNowCommand.CanExecute(null));

    await model.UpdateAsync();

    Assert.True(model.IsRestartNeeded);
    Assert.True(model.HasBanner);
    Assert.Equal("Close and reopen the launcher to finish updating.", model.BannerText);
    Assert.Contains("no launcher", Assert.Single(_notices).Message);
    Assert.False(model.IsBusy);
    Assert.False(model.CanOfferUpdate);
    Assert.False(model.CanDismiss);
    Assert.True(model.HasRollBack);
    Assert.False(model.UpdateCommand.CanExecute(null));
    Assert.False(model.CheckNowCommand.CanExecute(null));
    Assert.False(model.RollBackCommand.CanExecute(null));
    Assert.False(model.LaterCommand.CanExecute(null));
    Assert.False(model.SkipCommand.CanExecute(null));

    await model.CheckNowAsync();
    await model.UpdateAsync();

    Assert.Equal(1, feed.LatestCalls);
    Assert.Single(_flow.Http.Requests);
  }

  [Fact]
  public async Task ARollBackAfterAFailedRestartSkipsTheBuildThatIsOnDisk()
  {
    var (model, _, editor) = Packaged(_ => throw new InvalidOperationException("no launcher"));
    await model.CheckNowAsync();
    await model.UpdateAsync();
    Assert.True(model.IsRestartNeeded);

    var coordinator = _flow.Coordinator(relaunch: arguments => _flow.Relaunches.Add(string.Join(' ', arguments)), editor: editor);
    var result = coordinator.RollBack();

    Assert.Equal(UpdateApplyStatus.Restarting, result.Status);
    Assert.Equal(UpdateFlow.NewTag, Assert.Single(_flow.Skipped));
    Assert.Equal("--rolled-back-from " + UpdateFlow.NewTag, Assert.Single(_flow.Relaunches));
  }

  [Fact]
  public async Task ARestartThatNeverHappensEndsTheBusyState()
  {
    var (model, _, _) = Packaged();
    var delay = new FakeDelays();
    model.Delay = delay.Wait;
    await model.CheckNowAsync();

    await model.UpdateAsync();

    Assert.True(model.IsBusy);
    Assert.False(model.IsRestartNeeded);
    Assert.Equal([UpdateViewModel.RestartWait], delay.Spans);

    delay.Complete(0);
    await Eventually(() => model.IsRestartNeeded);

    Assert.False(model.IsBusy);
    Assert.Equal("Close and reopen the launcher to finish updating.", model.BannerText);
    Assert.False(model.UpdateCommand.CanExecute(null));
  }

  [Fact]
  public async Task ARollBackRunsOffTheCallingThreadAndShowsProgress()
  {
    _flow.Rig.InstallFirst();
    var editor = _launcher.NewEditor();
    var callingThread = Environment.CurrentManagedThreadId;
    var restartThread = -1;
    UpdateViewModel? model = null;
    var progress = "";
    var busy = false;
    var coordinator = _flow.Coordinator(
      UpdateFlow.NewTag,
      editor: editor,
      relaunch: arguments =>
      {
        restartThread = Environment.CurrentManagedThreadId;
        progress = model!.StatusText;
        busy = model.IsBusy;
        _flow.Relaunches.Add(string.Join(' ', arguments));
      });
    model = Model(coordinator, editor);

    model.RollBackCommand.Execute(null);
    _questions[0].Answer(true);
    await Eventually(() => _flow.Relaunches.Count == 1);

    Assert.NotEqual(callingThread, restartThread);
    Assert.Equal("Rolling back...", progress);
    Assert.True(busy);
  }

  [Fact]
  public async Task AFailedRollBackRestartIsTerminalToo()
  {
    _flow.Rig.InstallFirst();
    var editor = _launcher.NewEditor();
    var model = Model(
      _flow.Coordinator(UpdateFlow.NewTag, editor: editor, relaunch: _ => throw new InvalidOperationException("no launcher")),
      editor);

    model.RollBackCommand.Execute(null);
    _questions[0].Answer(true);
    await Eventually(() => model.IsRestartNeeded);

    Assert.False(model.IsBusy);
    Assert.Contains("no launcher", Assert.Single(_notices).Message);
    Assert.False(model.RollBackCommand.CanExecute(null));
  }

  [Fact]
  public async Task AChannelChangeDuringACheckLeavesTheOfferAloneThenChecksAgain()
  {
    var editor = _launcher.NewEditor();
    editor.SetUpdateChannel(UpdateChannel.Stable);
    var blocking = new BlockingUpdateFeed(_flow.Feed(_flow.Offer()).Latest);
    var model = Model(_flow.Coordinator(feed: blocking, editor: editor), editor);
    blocking.Release();
    await model.CheckNowAsync();
    Assert.True(model.HasBanner);
    blocking.Hold();
    var running = model.CheckNowAsync();
    await Eventually(() => blocking.LatestCalls == 2);

    model.SelectedChannel = model.Channels[0];

    Assert.Equal(UpdateChannel.Nightly, editor.Current.UpdateChannel);
    Assert.True(model.HasBanner);
    Assert.Equal(2, blocking.LatestCalls);

    blocking.Release();
    await running;

    Assert.Equal(3, blocking.LatestCalls);
    Assert.True(model.HasBanner);
    Assert.Equal("nightly 2026-12-19 #26 is available.", model.StatusText);
  }

  [Fact]
  public async Task AChannelChangeDuringAnUpdateChecksAgainOnceItEnds()
  {
    var editor = _launcher.NewEditor();
    editor.SetUpdateChannel(UpdateChannel.Stable);
    var feed = _flow.Feed(_flow.Offer(sha: new string('a', 64)));
    var model = Model(_flow.Coordinator(feed: feed, editor: editor), editor);
    await model.CheckNowAsync();
    Assert.Equal(1, feed.LatestCalls);
    _flow.Http.OnRead = () => model.SelectedChannel = model.Channels[0];

    await model.UpdateAsync();

    Assert.Contains("checksum", Assert.Single(_notices).Message);
    await Eventually(() => feed.LatestCalls == 2);
    Assert.Equal(UpdateChannel.Nightly, editor.Current.UpdateChannel);
  }

  [Fact]
  public async Task AFailedAutomaticCheckLeavesTheOfferOnScreenAndAnUpToDateOneClearsIt()
  {
    var (model, feed, _) = Packaged();
    var delay = new FakeDelays();
    model.Delay = delay.Wait;
    await model.CheckNowAsync();
    Assert.True(model.HasBanner);
    model.StartAutomaticChecks();
    delay.Complete(0);
    await Eventually(() => delay.Spans.Count == 2);

    feed.Failure = new UpdateFeedException("offline");
    delay.Complete(1);
    await Eventually(() => delay.Spans.Count == 3);

    Assert.True(model.HasBanner);
    Assert.Equal("Could not check for updates: offline", model.StatusText);

    feed.Failure = null;
    feed.Latest = UpdateSamples.Release(UpdateFlow.OldTag);
    delay.Complete(2);
    await Eventually(() => delay.Spans.Count == 4);

    Assert.False(model.HasBanner);
    Assert.Equal("You have the newest nightly.", model.StatusText);
    model.Stop();
  }

  [Fact]
  public async Task ABlockedMessageLastsOnlyUntilADifferentOfferReplacesTheOffer()
  {
    var (model, feed, _) = Packaged();
    _flow.Running = [_flow.RunningEntry("ECS3DEditor")];
    await model.CheckNowAsync();
    await model.UpdateAsync();
    Assert.Equal("Close 1 editor to update.", model.BlockedText);

    await model.CheckNowAsync();

    Assert.Equal("Close 1 editor to update.", model.BlockedText);

    feed.Latest = UpdateSamples.Release("nightly-20261220.27");
    await model.CheckNowAsync();

    Assert.Null(model.BlockedText);
    Assert.Equal("ECS3D nightly 2026-12-20 #27 is available. You have nightly 2026-12-18 #5.", model.BannerText);
  }

  [Fact]
  public async Task AnUnexpectedErrorDuringACheckEndsTheCheckInsteadOfHangingIt()
  {
    var (model, feed, _) = Packaged();
    feed.Failure = new InvalidOperationException("boom");

    await model.CheckNowAsync();

    Assert.Equal("Could not check for updates: boom", model.StatusText);
    Assert.True(model.CheckNowCommand.CanExecute(null));

    feed.Failure = null;
    await model.CheckNowAsync();

    Assert.True(model.HasBanner);
  }

  [Fact]
  public async Task ASavedSkipThatFailsToSaveIsReportedThroughTheSettingsUpdate()
  {
    var (model, _, _) = Packaged();
    await model.CheckNowAsync();
    _launcher.Files.FailWrites = true;

    model.SkipCommand.Execute(null);

    var update = Assert.Single(_applied);
    Assert.True(update.SaveFailed);
    Assert.False(update.Saved);
    Assert.False(model.HasBanner);
  }

  [Fact]
  public async Task AHostedGameHoldsTheUpdateBackUntilItEnds()
  {
    var (model, _, _) = Packaged();
    await model.CheckNowAsync();
    _hold = "a game is being hosted";

    await model.UpdateAsync();

    Assert.Equal("Cannot update while a game is being hosted.", model.BlockedText);
    Assert.False(model.IsBusy);
    Assert.Empty(_flow.Http.Requests);
    Assert.Empty(_flow.Relaunches);
    Assert.True(model.RetryCommand.CanExecute(null));

    _hold = null;
    await model.UpdateAsync();

    Assert.Null(model.BlockedText);
    Assert.Single(_flow.Relaunches);
  }

  [Fact]
  public async Task AProjectBeingCreatedHoldsARollBackBack()
  {
    _flow.Rig.InstallFirst();
    var editor = _launcher.NewEditor();
    var model = Model(_flow.Coordinator(UpdateFlow.NewTag, editor: editor), editor);
    _hold = "a project is being created";

    model.RollBackCommand.Execute(null);
    _questions[0].Answer(true);
    await Eventually(() => _notices.Count == 1);

    Assert.Equal("Cannot roll back while a project is being created.", Assert.Single(_notices).Message);
    Assert.Empty(_flow.Relaunches);
    Assert.False(model.IsBusy);

    _hold = null;
    model.RollBackCommand.Execute(null);
    _questions[1].Answer(true);
    await Eventually(() => _flow.Relaunches.Count == 1);
  }
}
