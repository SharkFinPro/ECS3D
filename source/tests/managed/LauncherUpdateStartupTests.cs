using System;
using System.IO;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateStartupTests : IDisposable
{
  private readonly UpdateRig _rig = new();

  public void Dispose() => _rig.Dispose();

  [Fact]
  public void RecoveryUndoesAnInterruptedUpdateInAnInstalledPackage()
  {
    var before = _rig.Current();
    Assert.Throws<SimulatedCrashException>(() => _rig.Installer(new CrashingMover(3)).Install(_rig.Stage("crashed")));

    var recovered = UpdateStartup.Recover(_rig.Root, _rig.Log);

    Assert.True(recovered.Recovered);
    Assert.Null(recovered.Failure);
    Assert.Equal(before, _rig.Current());
    Assert.False(File.Exists(_rig.Layout.JournalFile));
  }

  [Fact]
  public void RecoveryLeavesAFolderWithoutBuildInformationAlone()
  {
    var leftover = Path.Combine(_rig.Layout.DownloadDirectory, "partial.zip");
    Directory.CreateDirectory(_rig.Layout.DownloadDirectory);
    File.WriteAllText(leftover, "x");
    File.Delete(Path.Combine(_rig.Root, "build.json"));

    Assert.False(UpdateStartup.Recover(_rig.Root, _rig.Log).Recovered);
    Assert.True(File.Exists(leftover));

    File.WriteAllText(Path.Combine(_rig.Root, "build.json"), "old-build");
    Assert.False(UpdateStartup.Recover(_rig.Root, _rig.Log).Recovered);
    Assert.False(File.Exists(leftover));
  }

  [Theory]
  [InlineData("--updated-from", "Updated to nightly 2026-12-19 #26.")]
  [InlineData("--rolled-back-from", "Rolled back to nightly 2026-12-19 #26.")]
  public void TheNoticeNamesTheBuildTheLauncherNowIs(string flag, string expected)
  {
    var installed = UpdateSamples.Installed("nightly-20261219.26");

    Assert.Equal(expected, UpdateStartup.Notice([flag, "nightly-20261218.5"], installed));
  }

  [Fact]
  public void NoNoticeWithoutTheFlagOrWithoutAPackage()
  {
    var installed = UpdateSamples.Installed("nightly-20261219.26");

    Assert.Null(UpdateStartup.Notice([], installed));
    Assert.Null(UpdateStartup.Notice(["--other"], installed));
    Assert.Null(UpdateStartup.Notice(["--updated-from", "nightly-20261218.5"], null));
  }

  [Fact]
  public void TheRelauncherStartsTheLauncherUntiedFromThisOne()
  {
    var runner = new RecordingProcessRunner();

    new LauncherRelauncher(runner, _rig.Layout).Start(["--updated-from", "nightly-20261218.5"]);

    var launch = Assert.Single(runner.Launches);
    Assert.Equal(Path.Combine(_rig.Layout.InstallDirectory, _rig.Layout.LauncherFileName), launch.FileName);
    Assert.Equal(["--updated-from", "nightly-20261218.5"], launch.Arguments);
    Assert.Equal(_rig.Layout.InstallDirectory, launch.WorkingDirectory);
    Assert.False(launch.EndWithLauncher);
  }

  [Fact]
  public void TheRelauncherPassesEachArgumentWhole()
  {
    var runner = new RecordingProcessRunner();

    new LauncherRelauncher(runner, _rig.Layout).Start(["--updated-from", "a tag with spaces"]);

    Assert.Equal(["--updated-from", "a tag with spaces"], Assert.Single(runner.Launches).Arguments);
  }

  [Fact]
  public void RecoveryThatThrowsAnythingIsReportedNotRaised()
  {
    var recovery = UpdateStartup.Recover(null!, _rig.Log);

    Assert.False(recovery.Recovered);
    Assert.NotNull(recovery.Failure);
    Assert.NotEmpty(_rig.Log.Errors);
    Assert.Equal("The last update could not be finished: " + recovery.Failure, UpdateStartup.FailureNotice(recovery));
    Assert.Null(UpdateStartup.FailureNotice(UpdateStartup.Recover(_rig.Root, _rig.Log)));
  }
  [Fact]
  public void ARestartStartsTheLauncherThenExits()
  {
    var order = new System.Collections.Generic.List<string>();
    var restart = new LauncherRestart(arguments => order.Add("start " + string.Join(" ", arguments))) { Exit = () => order.Add("exit") };

    restart.Request(["--updated-from", "x"]);

    Assert.Equal(["start --updated-from x", "exit"], order);
  }

  [Fact]
  public void AFailedStartKeepsTheLauncherRunning()
  {
    var exited = false;
    var restart = new LauncherRestart(_ => throw new ProcessStartException("no")) { Exit = () => exited = true };

    Assert.Throws<ProcessStartException>(() => restart.Request(["--updated-from", "x"]));
    Assert.False(exited);
  }
}
