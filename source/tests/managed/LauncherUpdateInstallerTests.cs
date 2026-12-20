using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public sealed class LauncherUpdateInstallerTests
{
  private static FileStream HoldLock(UpdateRig rig)
  {
    Directory.CreateDirectory(rig.Layout.UpdateRoot);
    return new FileStream(Path.Combine(rig.Layout.UpdateRoot, "update.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
  }

  // Installs a first update whose final filing-away move fails, leaving the old package only in previous.next.
  private static IReadOnlyDictionary<string, string> InstallFirstWithoutFilingAway(UpdateRig rig)
  {
    rig.Stage("first");
    int filingMove = UpdateMoveCounts.Install(false) + 1;
    rig.Installer(new FailingMover(filingMove, 5)).Install(rig.StagedDirectory);
    return rig.Current();
  }

  [Fact]
  public void InstallSwapsTheStagedPackageInAndKeepsTheOldOne()
  {
    using var rig = new UpdateRig();
    string staged = rig.Stage("new");
    var installer = rig.Installer();

    installer.Install(staged);

    var current = rig.Current();
    Assert.Equal("new", current["build.json"]);
    Assert.Equal("new-a", current["a.txt"]);
    Assert.Equal("new-x", current["newdir/x.txt"]);
    Assert.DoesNotContain("old-only.txt", current.Keys);
    Assert.DoesNotContain("sub/nested.txt", current.Keys);
    rig.AssertSettled(current, rig.Original);
    Assert.False(Directory.Exists(staged));
  }

  [Fact]
  public void ASecondInstallReplacesThePreviousWithTheFirstUpdate()
  {
    using var rig = new UpdateRig();
    var firstUpdate = rig.InstallFirst();

    rig.Installer().Install(rig.Stage("second", "pkg2"));

    Assert.Equal("second", rig.Current()["build.json"]);
    rig.AssertSettled(rig.Current(), firstUpdate);
  }

  [Fact]
  public void InstallRejectsAPackageWithoutBuildJsonAndMovesNothing()
  {
    using var rig = new UpdateRig();
    string staged = rig.Stage("new");
    File.Delete(Path.Combine(staged, "build.json"));
    var mover = new CountingMover();

    Assert.Throws<UpdateInstallException>(() => rig.Installer(mover).Install(staged));
    Assert.Empty(mover.Calls);
    Assert.Equal(rig.Original, rig.Current());

    File.WriteAllText(Path.Combine(staged, "build.json"), "new");
    rig.Installer(mover).Install(staged);
    Assert.Equal("new", rig.Current()["build.json"]);
  }

  [Fact]
  public void InstallRejectsAFolderOutsideTheUpdateFolderAndMovesNothing()
  {
    using var rig = new UpdateRig();
    string outside = Path.Combine(rig.Root, "outside");
    Directory.CreateDirectory(outside);
    File.WriteAllText(Path.Combine(outside, "build.json"), "new");
    var mover = new CountingMover();

    Assert.Throws<UpdateInstallException>(() => rig.Installer(mover).Install(outside));
    Assert.Empty(mover.Calls);

    string inside = Path.Combine(rig.Layout.StagingDirectory, "pkg");
    Directory.CreateDirectory(inside);
    File.WriteAllText(Path.Combine(inside, "build.json"), "new");
    rig.Installer(mover).Install(inside);
    Assert.Equal("new", rig.Current()["build.json"]);
  }

  [Fact]
  public void InstallRejectsAMissingFolderAndMovesNothing()
  {
    using var rig = new UpdateRig();
    var mover = new CountingMover();

    Assert.Throws<UpdateInstallException>(() => rig.Installer(mover).Install(Path.Combine(rig.Layout.StagingDirectory, "none")));
    Assert.Empty(mover.Calls);
    Assert.Equal(rig.Original, rig.Current());
  }

  [Fact]
  public void TheLauncherFileMovesLastOnTheWayOutAndFirstOnTheWayIn()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    var mover = new CountingMover();

    rig.Installer(mover).Install(rig.StagedDirectory);

    string launcher = rig.Layout.LauncherFileName;
    int outCount = rig.Original.Keys.Count(key => !key.Contains('/'));
    var outMoves = mover.Calls.Take(outCount).ToList();
    var inMoves = mover.Calls.Skip(outCount).ToList();
    Assert.All(outMoves, call => Assert.StartsWith(rig.Root, call.Source));
    Assert.Equal(launcher, Path.GetFileName(outMoves[^1].Source));
    Assert.Equal(launcher, Path.GetFileName(inMoves[0].Destination));
    Assert.DoesNotContain(outMoves.Take(outMoves.Count - 1), call => Path.GetFileName(call.Source) == launcher);
  }

  [Fact]
  public void AFailureAtAnyMoveRestoresTheInstallFolderAndTheSavedPrevious()
  {
    foreach (bool withPrevious in new[] { false, true })
    {
      int total = UpdateMoveCounts.Install(withPrevious);
      Assert.True(total > 6);

      for (int index = 1; index <= total; index++)
      {
        using var rig = new UpdateRig();
        var before = withPrevious ? rig.InstallFirst() : rig.Original;
        rig.Stage("second", "pkg2");
        var stagedBefore = UpdateRig.Snapshot(rig.SecondStagedDirectory);

        var error = Assert.Throws<UpdateInstallException>(() => rig.Installer(new FailingMover(index, 5)).Install(rig.SecondStagedDirectory));

        Assert.IsType<IOException>(error.InnerException);
        Assert.Equal(stagedBefore, UpdateRig.Snapshot(rig.SecondStagedDirectory));
        rig.AssertSettled(before, withPrevious ? rig.Original : null);
      }
    }
  }

  [Fact]
  public void ATransientFailureIsRetriedAfterASleep()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    var sleeps = new List<TimeSpan>();

    rig.Installer(new FailingMover(3, 2), sleeps.Add).Install(rig.StagedDirectory);

    Assert.Equal(2, sleeps.Count);
    Assert.All(sleeps, sleep => Assert.Equal(TimeSpan.FromMilliseconds(200), sleep));
    Assert.Equal("new", rig.Current()["build.json"]);
  }

  [Fact]
  public void APermanentFailureIsTriedFiveTimes()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    var mover = new FailingMover(1, 5);

    Assert.Throws<UpdateInstallException>(() => rig.Installer(mover).Install(rig.StagedDirectory));

    Assert.Equal(5, mover.Calls);
    Assert.Equal(rig.Original, rig.Current());
  }

  [Fact]
  public void APreviousThatCouldNotBeFiledAwayIsStillTheRollbackVersion()
  {
    using var rig = new UpdateRig();
    var firstUpdate = InstallFirstWithoutFilingAway(rig);

    Assert.False(Directory.Exists(rig.Layout.PreviousDirectory));
    Assert.Equal(rig.Original, UpdateRig.Snapshot(rig.NextDirectory));
    var installer = rig.Installer();
    Assert.True(installer.HasPrevious);
    Assert.Equal(rig.NextDirectory, installer.PreviousPackageDirectory);

    installer.RollBack();

    rig.AssertSettled(rig.Original, null);
    Assert.NotEqual(firstUpdate, rig.Current());
  }

  [Fact]
  public void HasPreviousIsFalseUntilAnUpdateHasBeenInstalled()
  {
    using var rig = new UpdateRig();
    Assert.False(rig.Installer().HasPrevious);
    Assert.Null(rig.Installer().PreviousPackageDirectory);

    rig.InstallFirst();

    Assert.True(rig.Installer().HasPrevious);
    Assert.Equal(rig.Layout.PreviousDirectory, rig.Installer().PreviousPackageDirectory);
  }

  [Fact]
  public void CleanUpFilesAwayAPreviousThatIsStillWaiting()
  {
    using var rig = new UpdateRig();
    InstallFirstWithoutFilingAway(rig);
    var installer = rig.Installer();
    Assert.Equal(rig.NextDirectory, installer.PreviousPackageDirectory);

    installer.CleanUp();

    Assert.False(Directory.Exists(rig.NextDirectory));
    Assert.Equal(rig.Original, UpdateRig.Snapshot(rig.Layout.PreviousDirectory));
    Assert.Equal(rig.Layout.PreviousDirectory, installer.PreviousPackageDirectory);
  }

  [Fact]
  public void CleanUpKeepsAPreviousItStillCannotFileAway()
  {
    using var rig = new UpdateRig();
    InstallFirstWithoutFilingAway(rig);
    var installer = rig.Installer(new FailingMover(1, 5));

    installer.CleanUp();

    Assert.Equal(rig.Original, UpdateRig.Snapshot(rig.NextDirectory));
    Assert.Equal(rig.NextDirectory, installer.PreviousPackageDirectory);
    installer.RollBack();
    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void AnInstallFilesAwayALeftoverPreviousBeforeSwapping()
  {
    using var rig = new UpdateRig();
    var firstUpdate = InstallFirstWithoutFilingAway(rig);
    rig.Stage("second", "pkg2");

    rig.Installer().Install(rig.SecondStagedDirectory);

    Assert.Equal("second", rig.Current()["build.json"]);
    rig.AssertSettled(rig.Current(), firstUpdate);
  }

  [Fact]
  public void RollBackRestoresTheOriginalAndDropsThePrevious()
  {
    using var rig = new UpdateRig();
    rig.InstallFirst();

    rig.Installer().RollBack();

    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void RollBackWithoutAPreviousThrowsAndChangesNothing()
  {
    using var rig = new UpdateRig();
    var installer = rig.Installer();

    Assert.Throws<UpdateInstallException>(installer.RollBack);
    rig.AssertSettled(rig.Original, null);

    rig.InstallFirst();
    installer.RollBack();
    Assert.Throws<UpdateInstallException>(installer.RollBack);
    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void AFailureAtAnyRollBackMoveRestoresTheCurrentInstall()
  {
    int total = UpdateMoveCounts.RollBack();
    Assert.True(total > 6);

    for (int index = 1; index <= total; index++)
    {
      using var rig = new UpdateRig();
      var firstUpdate = rig.InstallFirst();

      Assert.Throws<UpdateInstallException>(() => rig.Installer(new FailingMover(index, 5)).RollBack());

      rig.AssertSettled(firstUpdate, rig.Original);
    }
  }

  [Fact]
  public void RollBackClearsALeftoverRolledBackFolder()
  {
    using var rig = new UpdateRig();
    rig.InstallFirst();
    string leftover = Path.Combine(rig.Layout.UpdateRoot, "rolledback");
    Directory.CreateDirectory(leftover);
    File.WriteAllText(Path.Combine(leftover, "build.json"), "stale");

    rig.Installer().RollBack();

    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void TwoInstallsThenARollBackReturnToTheFirstUpdateWithNothingEarlier()
  {
    using var rig = new UpdateRig();
    var firstUpdate = rig.InstallFirst();
    var installer = rig.Installer();
    installer.Install(rig.Stage("second", "pkg2"));

    installer.RollBack();

    rig.AssertSettled(firstUpdate, null);
  }

  [Fact]
  public void CleanUpRemovesTheWorkFoldersButKeepsThePrevious()
  {
    using var rig = new UpdateRig();
    var installer = rig.Installer();
    var firstUpdate = rig.InstallFirst();
    Directory.CreateDirectory(Path.Combine(rig.Layout.DownloadDirectory, "d"));
    rig.Stage("again", "pkg2");
    Directory.CreateDirectory(Path.Combine(rig.Layout.UpdateRoot, "rolledback"));
    Directory.CreateDirectory(Path.Combine(rig.Layout.UpdateRoot, "discard-abc"));

    installer.CleanUp();

    Assert.False(Directory.Exists(rig.Layout.DownloadDirectory));
    Assert.False(Directory.Exists(rig.Layout.StagingDirectory));
    Assert.False(Directory.Exists(Path.Combine(rig.Layout.UpdateRoot, "rolledback")));
    Assert.False(Directory.Exists(Path.Combine(rig.Layout.UpdateRoot, "discard-abc")));
    rig.AssertSettled(firstUpdate, rig.Original);
    installer.CleanUp();
  }

  [Fact]
  public void InstallStopsWhenAnotherLauncherHoldsTheUpdateLock()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    var mover = new CountingMover();
    using (HoldLock(rig))
    {
      Assert.Throws<UpdateInstallException>(() => rig.Installer(mover).Install(rig.StagedDirectory));
      Assert.Empty(mover.Calls);
      Assert.Equal(rig.Original, rig.Current());
    }

    rig.Installer(mover).Install(rig.StagedDirectory);
    Assert.Equal("new", rig.Current()["build.json"]);
  }

  [Fact]
  public void RollBackStopsWhenAnotherLauncherHoldsTheUpdateLock()
  {
    using var rig = new UpdateRig();
    var firstUpdate = rig.InstallFirst();
    using (HoldLock(rig))
    {
      Assert.Throws<UpdateInstallException>(() => rig.Installer().RollBack());
      rig.AssertSettled(firstUpdate, rig.Original);
    }

    rig.Installer().RollBack();
    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void RecoverReturnsFalseAndCleanUpDoesNothingWhileAnotherLauncherHoldsTheUpdateLock()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(7)).Install(rig.StagedDirectory));
    Directory.CreateDirectory(rig.Layout.DownloadDirectory);
    using (HoldLock(rig))
    {
      Assert.False(rig.Installer().Recover());
      rig.Installer().CleanUp();
      Assert.True(File.Exists(rig.Layout.JournalFile));
      Assert.True(Directory.Exists(rig.Layout.DownloadDirectory));
    }

    Assert.True(rig.Installer().Recover());
    rig.Installer().CleanUp();
    Assert.False(Directory.Exists(rig.Layout.DownloadDirectory));
    Assert.Equal(rig.Original, rig.Current());
  }

  [Fact]
  public void ARunningOldLauncherInThePreviousDoesNotStopAnInstall_OnWindows()
  {
    if (!OperatingSystem.IsWindows())
    {
      return; // Only Windows keeps a running executable from being deleted.
    }

    using var rig = new UpdateRig();
    string launcher = Path.Combine(rig.Root, rig.Layout.LauncherFileName);
    File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), launcher, overwrite: true);
    var info = new System.Diagnostics.ProcessStartInfo(launcher, "/k") { RedirectStandardInput = true, UseShellExecute = false, CreateNoWindow = true };
    using var running = System.Diagnostics.Process.Start(info)!;
    var installer = rig.Installer();
    try
    {
      var firstUpdate = rig.InstallFirst();

      installer.Install(rig.Stage("second", "pkg2"));

      Assert.Equal("second", rig.Current()["build.json"]);
      Assert.Equal(firstUpdate, rig.Previous());
      Assert.Single(Directory.GetDirectories(rig.Layout.UpdateRoot, "discard-*"));
      installer.CleanUp();
      Assert.Single(Directory.GetDirectories(rig.Layout.UpdateRoot, "discard-*"));
    }
    finally
    {
      running.Kill();
      running.WaitForExit();
    }

    installer.CleanUp();
    Assert.Empty(Directory.GetDirectories(rig.Layout.UpdateRoot, "discard-*"));
  }

  [Fact]
  public void SymlinksInAPackageSurviveInstallAndRollBack_OnUnix()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Creating symlinks needs elevation on Windows.
    }

    using var rig = new UpdateRig();
    File.CreateSymbolicLink(Path.Combine(rig.Root, "old-file-link"), "a.txt");
    Directory.CreateSymbolicLink(Path.Combine(rig.Root, "old-dir-link"), "sub");
    string staged = rig.Stage("new");
    File.CreateSymbolicLink(Path.Combine(staged, "new-file-link"), "a.txt");
    Directory.CreateSymbolicLink(Path.Combine(staged, "new-dir-link"), "newdir");
    var installer = rig.Installer();

    installer.Install(staged);

    Assert.Equal("newdir", new DirectoryInfo(Path.Combine(rig.Root, "new-dir-link")).LinkTarget);
    Assert.Equal("a.txt", new FileInfo(Path.Combine(rig.Root, "new-file-link")).LinkTarget);
    Assert.Equal("sub", new DirectoryInfo(Path.Combine(rig.Layout.PreviousDirectory, "old-dir-link")).LinkTarget);

    installer.RollBack();

    Assert.Equal("sub", new DirectoryInfo(Path.Combine(rig.Root, "old-dir-link")).LinkTarget);
    Assert.Equal("a.txt", new FileInfo(Path.Combine(rig.Root, "old-file-link")).LinkTarget);
    Assert.True(Directory.Exists(Path.Combine(rig.Root, "sub")));
  }
}
