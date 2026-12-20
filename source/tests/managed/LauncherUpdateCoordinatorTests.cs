using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateCoordinatorTests : IDisposable
{
  private readonly UpdateFlow _flow = new();

  public void Dispose() => _flow.Dispose();

  [Fact]
  public async Task AnUpdateInstallsTheNewFilesKeepsTheOldOnesAndRestarts()
  {
    var coordinator = _flow.Coordinator();

    var result = await coordinator.UpdateAsync(_flow.Offer(), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Restarting, result.Status);
    Assert.Equal("new-a", _flow.Rig.Current()["a.txt"]);
    Assert.Equal("old-a", _flow.Rig.Previous()["a.txt"]);
    Assert.Equal("--updated-from " + UpdateFlow.OldTag, Assert.Single(_flow.Relaunches));
    _flow.AssertLeftoversGone();
    Assert.True(coordinator.CanRollBack);
    Assert.Equal(UpdateFlow.OldTag, coordinator.PreviousBuild!.Tag);
  }

  [Fact]
  public async Task DownloadProgressReachesTheCaller()
  {
    var reports = new List<DownloadProgress>();

    await _flow.Coordinator().UpdateAsync(_flow.Offer(), new SyncProgress<DownloadProgress>(reports.Add), CancellationToken.None);

    Assert.NotEmpty(reports);
  }

  [Fact]
  public async Task RunningAppsBlockTheUpdateBeforeAnythingIsDownloaded()
  {
    var coordinator = _flow.Coordinator();
    var offer = _flow.Offer();
    _flow.Running = [_flow.RunningEntry("ECS3DEditor"), _flow.RunningEntry("ECS3DClient"), _flow.RunningEntry("ECS3DClient")];

    var blocked = await coordinator.UpdateAsync(offer, null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Blocked, blocked.Status);
    Assert.Equal(new EngineProcessCounts(1, 2, 0), blocked.Running);
    Assert.Empty(_flow.Http.Requests);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());

    _flow.Running = [];
    Assert.Equal(UpdateApplyStatus.Restarting, (await coordinator.UpdateAsync(offer, null, CancellationToken.None)).Status);
    Assert.Single(_flow.Http.Requests);
  }

  [Fact]
  public async Task AppsStartedDuringTheDownloadBlockTheInstallAndLeaveNothingBehind()
  {
    _flow.RunningByCall = call => call == 0 ? [] : [_flow.RunningEntry("ECS3DServer")];

    var result = await _flow.Coordinator().UpdateAsync(_flow.Offer(), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Blocked, result.Status);
    Assert.Equal(new EngineProcessCounts(0, 0, 1), result.Running);
    Assert.Single(_flow.Http.Requests);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task AWindowsSecurityBlockOfAnExtractedFileReachesTheCallerUnchanged()
  {
    var offer = _flow.Offer();
    var blocked = _flow.Coordinator(extract: Extractor(null, path =>
    {
      if (path.EndsWith("a.txt", StringComparison.Ordinal))
      {
        throw new IOException("The file contains a virus.", unchecked((int)0x800700E1));
      }
    }));

    var result = await blocked.UpdateAsync(offer, null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.StartsWith("Windows security blocked ECS3D-pkg/a.txt. The update was not installed.", result.Error);
    Assert.EndsWith("consider reporting this release.", result.Error);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    _flow.AssertLeftoversGone();

    var control = await _flow.Coordinator(extract: Extractor(null, _ => { })).UpdateAsync(offer, null, CancellationToken.None);
    Assert.Equal(UpdateApplyStatus.Restarting, control.Status);
  }

  [Fact]
  public async Task AFileRemovedAfterExtractionReachesTheCallerUnchanged()
  {
    var offer = _flow.Offer();
    var removing = _flow.Coordinator(extract: Extractor(staging => File.Delete(Path.Combine(staging, "ECS3D-pkg", "a.txt")), null));

    var result = await removing.UpdateAsync(offer, null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.StartsWith("ECS3D-pkg/a.txt disappeared after extraction; security software may have removed it.", result.Error);
    Assert.EndsWith("consider reporting this release.", result.Error);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    _flow.AssertLeftoversGone();

    var control = await _flow.Coordinator(extract: Extractor(null, null)).UpdateAsync(offer, null, CancellationToken.None);
    Assert.Equal(UpdateApplyStatus.Restarting, control.Status);
  }

  private static Func<string, string, CancellationToken, string> Extractor(Action<string>? afterExtract, Action<string>? probe) =>
    (archive, staging, token) => PackageExtractor.ExtractToStaging(archive, staging, token, null, null, afterExtract, probe);
  [Fact]
  public async Task AChecksumMismatchFailsWithoutTouchingTheInstall()
  {
    var wrong = new string('a', 64);

    var result = await _flow.Coordinator().UpdateAsync(_flow.Offer(sha: wrong), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Contains("checksum", result.Error);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    Assert.NotEmpty(_flow.Rig.Log.Errors);
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task APackageOfAnotherBuildFailsWithoutTouchingTheInstall()
  {
    var result = await _flow.Coordinator().UpdateAsync(_flow.Offer(packageTag: "nightly-20261101.1"), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task APackageForAnotherPlatformFailsWithoutTouchingTheInstall()
  {
    var result = await _flow.Coordinator().UpdateAsync(_flow.Offer(platform: "windows-x64"), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task APackageWithoutBuildInformationFailsWithoutTouchingTheInstall()
  {
    var result = await _flow.Coordinator().UpdateAsync(_flow.Offer(withBuildFile: false), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Contains("build.json", result.Error);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task CancellingTheDownloadCleansUpAndRestartsNothing()
  {
    using var cancel = new CancellationTokenSource();
    _flow.Http.OnRead = cancel.Cancel;

    var result = await _flow.Coordinator().UpdateAsync(_flow.Offer(), null, cancel.Token);

    Assert.Equal(UpdateApplyStatus.Cancelled, result.Status);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task AnUnexpectedErrorWhileDownloadingFailsCleanlyAndCleansUp()
  {
    _flow.Http.OnRead = () => throw new InvalidOperationException("boom");

    var result = await _flow.Coordinator().UpdateAsync(_flow.Offer(), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Contains("boom", result.Error);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    _flow.AssertLeftoversGone();
  }

  [Fact]
  public async Task AnUnexpectedErrorBeforeTheDownloadFailsCleanlyAndTheNextTryWorks()
  {
    var offer = _flow.Offer();
    _flow.RunningByCall = _ => throw new InvalidOperationException("process list broke");

    var result = await _flow.Coordinator().UpdateAsync(offer, null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Contains("process list broke", result.Error);
    Assert.Empty(_flow.Http.Requests);
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());

    _flow.RunningByCall = null;
    Assert.Equal(UpdateApplyStatus.Restarting, (await _flow.Coordinator().UpdateAsync(offer, null, CancellationToken.None)).Status);
  }
  [Fact]
  public async Task ADevelopmentBuildNeverUpdates()
  {
    var result = await _flow.Coordinator(packaged: false).UpdateAsync(_flow.Offer(), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Empty(_flow.Http.Requests);
  }

  [Fact]
  public async Task AFailedRestartIsReportedAfterTheInstall()
  {
    var coordinator = _flow.Coordinator(relaunch: _ => throw new InvalidOperationException("no launcher"));

    var result = await coordinator.UpdateAsync(_flow.Offer(), null, CancellationToken.None);

    Assert.Equal(UpdateApplyStatus.InstalledNotRestarted, result.Status);
    Assert.Contains("no launcher", result.Error);
    Assert.Equal("new-a", _flow.Rig.Current()["a.txt"]);
  }

  [Fact]
  public async Task APreviousBuildStillWaitingToBeFiledAwayIsTheOneToRollBackTo()
  {
    _flow.Rig.Stage("first");
    var filingMove = UpdateMoveCounts.Install(false) + 1;
    _flow.Rig.Installer(new FailingMover(filingMove, 5)).Install(_flow.Rig.StagedDirectory);
    var coordinator = _flow.Coordinator("first");

    Assert.False(Directory.Exists(_flow.Rig.Layout.PreviousDirectory));
    Assert.True(coordinator.CanRollBack);
    Assert.Equal(UpdateFlow.OldTag, coordinator.PreviousBuild!.Tag);
  }
  [Fact]
  public async Task CheckingUsesTheSavedChannelAndSkippedTag()
  {
    var coordinator = _flow.Coordinator();

    var offered = await coordinator.CheckAsync(CancellationToken.None);
    _flow.Settings = _flow.Settings with { SkippedUpdate = UpdateFlow.NewTag };
    var skipped = await coordinator.CheckAsync(CancellationToken.None);
    var developer = await _flow.Coordinator(packaged: false).CheckAsync(CancellationToken.None);

    Assert.Equal(UpdateCheckStatus.Available, offered.Status);
    Assert.Equal(UpdateCheckStatus.Skipped, skipped.Status);
    Assert.Equal(UpdateCheckStatus.NotAPackage, developer.Status);
  }

  [Fact]
  public void SkippingStoresTheOfferedTag()
  {
    _flow.Coordinator().Skip(_flow.Offer());

    Assert.Equal(UpdateFlow.NewTag, Assert.Single(_flow.Skipped));
    Assert.Equal(UpdateFlow.NewTag, _flow.Settings.SkippedUpdate);
  }

  [Fact]
  public void RunningAppsAreCountedFromTheInstallFolder()
  {
    _flow.Running = [_flow.RunningEntry("ECS3DEditor"), _flow.RunningEntry("ECS3DServer"), new ProcessEntry(9, "ECS3DClient", Path.Combine(_flow.Work, "ECS3DClient"))];

    Assert.Equal(new EngineProcessCounts(1, 0, 1), _flow.Coordinator().RunningEngineApps());
  }

  [Fact]
  public void RollingBackRestoresTheKeptFilesSkipsTheBuildAndRestarts()
  {
    _flow.Rig.InstallFirst();
    var coordinator = _flow.Coordinator(UpdateFlow.NewTag);

    var result = coordinator.RollBack();

    Assert.Equal(UpdateApplyStatus.Restarting, result.Status);
    Assert.Equal("old-a", _flow.Rig.Current()["a.txt"]);
    Assert.Equal(UpdateFlow.NewTag, Assert.Single(_flow.Skipped));
    Assert.Equal("--rolled-back-from " + UpdateFlow.NewTag, Assert.Single(_flow.Relaunches));
  }

  [Fact]
  public void ADevelopmentBuildCannotRollBackEvenWithAKeptFolder()
  {
    _flow.Rig.InstallFirst();
    var snapshot = _flow.Rig.Current();

    var developer = _flow.Coordinator(packaged: false);
    var result = developer.RollBack();

    Assert.False(developer.CanRollBack);
    Assert.Null(developer.PreviousBuild);
    Assert.Equal(UpdateApplyStatus.Failed, result.Status);
    Assert.Equal(snapshot, _flow.Rig.Current());
    Assert.Empty(_flow.Relaunches);
    Assert.True(_flow.Coordinator(UpdateFlow.NewTag).CanRollBack);
  }

  [Fact]
  public void RollingBackIsBlockedByRunningApps()
  {
    _flow.Rig.InstallFirst();
    var snapshot = _flow.Rig.Current();
    _flow.Running = [_flow.RunningEntry("ECS3DEditor")];

    var result = _flow.Coordinator(UpdateFlow.NewTag).RollBack();

    Assert.Equal(UpdateApplyStatus.Blocked, result.Status);
    Assert.Equal(snapshot, _flow.Rig.Current());
    Assert.Empty(_flow.Skipped);
    Assert.Empty(_flow.Relaunches);
  }

  [Fact]
  public void NothingIsKeptBeforeTheFirstUpdate()
  {
    var coordinator = _flow.Coordinator();

    Assert.False(coordinator.CanRollBack);
    Assert.Null(coordinator.PreviousBuild);
    Assert.Equal(UpdateApplyStatus.Failed, coordinator.RollBack().Status);
  }

  [Fact]
  public void StartupRecoveryUndoesAnInterruptedUpdate()
  {
    Assert.Throws<SimulatedCrashException>(() => _flow.Rig.Installer(new CrashingMover(3)).Install(_flow.Rig.Stage("crashed")));
    Assert.True(File.Exists(_flow.Rig.Layout.JournalFile));

    var recovery = UpdateCoordinator.StartupRecover(_flow.Rig.Installer(), _flow.Rig.Log);

    Assert.True(recovery.Recovered);
    Assert.Null(recovery.Failure);
    Assert.False(File.Exists(_flow.Rig.Layout.JournalFile));
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void StartupRecoveryThatFailsReportsTheReasonInsteadOfThrowing(bool unexpected)
  {
    Assert.Throws<SimulatedCrashException>(() => _flow.Rig.Installer(new CrashingMover(3)).Install(_flow.Rig.Stage("crashed")));
    IUpdateMover failing = unexpected ? new ThrowingMover(new InvalidOperationException("odd")) : new FailingMover(1, 100);

    var recovery = UpdateCoordinator.StartupRecover(_flow.Rig.Installer(failing, _ => { }), _flow.Rig.Log);

    Assert.False(recovery.Recovered);
    Assert.NotNull(recovery.Failure);
    Assert.Contains(unexpected ? "odd" : "undone", recovery.Failure);
    Assert.NotEmpty(_flow.Rig.Log.Errors);
    Assert.True(File.Exists(_flow.Rig.Layout.JournalFile));
  }

  [Fact]
  public void StartupRecoveryWithoutAJournalDoesNothingAndTidiesLeftovers()
  {
    Directory.CreateDirectory(_flow.Rig.Layout.DownloadDirectory);

    var recovery = UpdateCoordinator.StartupRecover(_flow.Rig.Installer(), _flow.Rig.Log);

    Assert.False(recovery.Recovered);
    Assert.Null(recovery.Failure);
    Assert.False(Directory.Exists(_flow.Rig.Layout.DownloadDirectory));
    Assert.Equal(_flow.Untouched, _flow.Rig.Current());
  }
}
