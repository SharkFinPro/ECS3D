using System;
using System.Collections.Generic;
using System.IO;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public sealed class LauncherUpdateRecoveryTests
{
  private static void WriteJournal(UpdateRig rig, string text)
  {
    Directory.CreateDirectory(rig.Layout.UpdateRoot);
    File.WriteAllText(rig.Layout.JournalFile, text);
  }

  // A rig with a staged second package, and a saved previous version when asked for.
  private static UpdateRig Prepare(bool withPrevious, out IReadOnlyDictionary<string, string> baseline)
  {
    var rig = new UpdateRig();
    baseline = withPrevious ? rig.InstallFirst() : rig.Original;
    rig.Stage("second", "pkg2");
    return rig;
  }

  // A swap interrupted in the middle of its moves is undone whether the crash came before or after a move.
  // A crash after the very last move is undone too: the journal cannot tell a finished swap from a late crash,
  // and undoing leaves the known old package so the update can simply be offered again.
  [Fact]
  public void ACrashAtAnyMoveIsUndoneByRecoverAndKeepsTheSavedPrevious()
  {
    foreach (bool withPrevious in new[] { false, true })
    {
      int total = UpdateMoveCounts.Install(withPrevious);
      foreach (bool after in new[] { false, true })
      {
        for (int index = 1; index <= total; index++)
        {
          using var rig = Prepare(withPrevious, out var baseline);
          var stagedBefore = UpdateRig.Snapshot(rig.SecondStagedDirectory);
          Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(index, after)).Install(rig.SecondStagedDirectory));
          Assert.True(File.Exists(rig.Layout.JournalFile));

          Assert.True(rig.Installer().Recover());

          rig.AssertSettled(baseline, withPrevious ? rig.Original : null);
          Assert.Equal(stagedBefore, UpdateRig.Snapshot(rig.SecondStagedDirectory));
          Assert.False(rig.Installer().Recover());
        }
      }
    }
  }

  [Fact]
  public void ACrashBeforeTheFinalFilingAwayLeavesTheOldPackageAsTheRollbackVersion()
  {
    foreach (bool withPrevious in new[] { false, true })
    {
      using var rig = Prepare(withPrevious, out var baseline);
      int filingMove = UpdateMoveCounts.Install(withPrevious) + 1;
      Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(filingMove)).Install(rig.SecondStagedDirectory));
      var installed = rig.Current();

      Assert.False(rig.Installer().Recover());

      Assert.Equal("second", installed["build.json"]);
      Assert.False(Directory.Exists(rig.Layout.PreviousDirectory));
      Assert.True(Directory.Exists(rig.NextDirectory));
      var installer = rig.Installer();
      Assert.True(installer.HasPrevious);
      Assert.Equal(baseline, UpdateRig.Snapshot(rig.NextDirectory));
      installer.RollBack();
      rig.AssertSettled(baseline, null);
    }
  }

  [Fact]
  public void ACrashRightAfterTheFinalFilingAwayLosesNothing()
  {
    foreach (bool withPrevious in new[] { false, true })
    {
      using var rig = Prepare(withPrevious, out var baseline);
      int filingMove = UpdateMoveCounts.Install(withPrevious) + 1;
      Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(filingMove, true)).Install(rig.SecondStagedDirectory));

      Assert.False(rig.Installer().Recover());

      rig.AssertSettled(rig.Current(), baseline);
      Assert.Equal("second", rig.Current()["build.json"]);
    }
  }

  [Fact]
  public void AnEmptyStagedFolderLeftAfterTheJournalIsGoneBlocksNothing()
  {
    using var rig = new UpdateRig();
    var installer = rig.Installer();
    installer.Install(rig.Stage("first"));
    Directory.CreateDirectory(rig.StagedDirectory);

    Assert.False(installer.Recover());
    installer.CleanUp();
    Assert.False(Directory.Exists(rig.StagedDirectory));
    installer.Install(rig.Stage("second", "pkg2"));

    Assert.Equal("second", rig.Current()["build.json"]);
  }

  [Fact]
  public void ARollBackCrashAtAnyMoveIsUndoneByRecover()
  {
    int total = UpdateMoveCounts.RollBack();
    foreach (bool after in new[] { false, true })
    {
      for (int index = 1; index <= total; index++)
      {
        using var rig = new UpdateRig();
        var firstUpdate = rig.InstallFirst();
        Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(index, after)).RollBack());

        Assert.True(rig.Installer().Recover());

        rig.AssertSettled(firstUpdate, rig.Original);
      }
    }
  }

  [Fact]
  public void ARollBackAfterARecoveredCrashReturnsToTheOriginal()
  {
    using var rig = Prepare(true, out var firstUpdate);
    Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(7)).Install(rig.SecondStagedDirectory));
    var installer = rig.Installer();
    Assert.Throws<UpdateInstallException>(installer.RollBack);
    Assert.True(installer.Recover());
    Assert.Equal(firstUpdate, rig.Current());

    installer.RollBack();

    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void ARecoveryInterruptedAtAnyMoveCanBeRunAgain()
  {
    int total = UpdateMoveCounts.Install(false);

    for (int install = 1; install <= total; install++)
    {
      bool finished = false;
      int recovery = 0;
      while (!finished)
      {
        recovery++;
        using var rig = new UpdateRig();
        rig.Stage("new");
        Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(install)).Install(rig.StagedDirectory));
        finished = true;
        try
        {
          rig.Installer(new CrashingMover(recovery)).Recover();
        }
        catch (SimulatedCrashException)
        {
          finished = false;
        }

        if (!finished)
        {
          Assert.True(File.Exists(rig.Layout.JournalFile));
          Assert.True(rig.Installer().Recover());
        }

        rig.AssertSettled(rig.Original, null);
      }
    }
  }

  [Fact]
  public void ARecoveryThatFailsKeepsTheJournalAndCanBeRetried()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(UpdateMoveCounts.Install(false) - 1)).Install(rig.StagedDirectory));

    var error = Assert.Throws<UpdateInstallException>(() => rig.Installer(new FailingMover(2, 5)).Recover());

    Assert.IsType<IOException>(error.InnerException);
    Assert.True(File.Exists(rig.Layout.JournalFile));
    Assert.True(rig.Installer().Recover());
    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void AnUnreadableJournalIsRetriedAndKeptNotSetAside_OnWindows()
  {
    if (!OperatingSystem.IsWindows())
    {
      return; // A share-none handle only blocks readers on Windows.
    }

    using var rig = new UpdateRig();
    rig.Stage("new");
    Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(7)).Install(rig.StagedDirectory));
    var sleeps = new List<TimeSpan>();
    using (new FileStream(rig.Layout.JournalFile, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
    {
      Assert.Throws<UpdateInstallException>(() => rig.Installer(null, sleeps.Add).Recover());
      Assert.Equal(4, sleeps.Count);
      Assert.True(File.Exists(rig.Layout.JournalFile));
    }

    Assert.True(rig.Installer().Recover());
    rig.AssertSettled(rig.Original, null);
  }

  [Fact]
  public void ABusyJournalDeleteIsRetriedInsteadOfUndoingTheInstall_OnWindows()
  {
    if (!OperatingSystem.IsWindows())
    {
      return; // Only Windows refuses to delete an open file.
    }

    using var rig = new UpdateRig();
    rig.Stage("new");
    FileStream? held = null;
    int sleeps = 0;
    var mover = new HookMover(UpdateMoveCounts.Install(false),
      () => held = new FileStream(rig.Layout.JournalFile, FileMode.Open, FileAccess.Read, FileShare.None));

    rig.Installer(mover, _ =>
    {
      if (++sleeps == 2)
      {
        held!.Dispose();
      }
    }).Install(rig.StagedDirectory);

    Assert.Equal(2, sleeps);
    Assert.Equal("new", rig.Current()["build.json"]);
    rig.AssertSettled(rig.Current(), rig.Original);
  }

  [Fact]
  public void RecoverWithoutAJournalDoesNothing()
  {
    using var rig = new UpdateRig();

    Assert.False(rig.Installer().Recover());
    Assert.Equal(rig.Original, rig.Current());
  }

  [Theory]
  [InlineData("")]
  [InlineData("{ not json")]
  [InlineData("{\"phase\":\"sideways\",\"source\":\"staging/pkg\",\"displaced\":\"previous.next\"}")]
  [InlineData("{\"phase\":\"out\",\"source\":\"../escape\",\"displaced\":\"previous.next\"}")]
  [InlineData("ABSOLUTE")]
  public void AJournalThatIsEmptyCorruptOrUntrustedIsSetAsideAndNothingIsMoved(string text)
  {
    using var rig = new UpdateRig();
    string content = text == "ABSOLUTE"
      ? "{\"phase\":\"out\",\"source\":\"" + rig.Root.Replace("\\", "\\\\") + "\",\"displaced\":\"previous.next\"}"
      : text;
    WriteJournal(rig, content);

    Assert.False(rig.Installer().Recover());

    Assert.False(File.Exists(rig.Layout.JournalFile));
    Assert.Single(Directory.GetFiles(rig.Layout.UpdateRoot, "swap.json.corrupt-*"));
    Assert.Equal(rig.Original, rig.Current());
    Assert.NotEmpty(rig.Log.Warnings);
  }

  [Fact]
  public void ASetAsideJournalBlocksInstallRollBackAndCleanUp()
  {
    using var rig = new UpdateRig();
    var firstUpdate = rig.InstallFirst();
    rig.Stage("second", "pkg2");
    Directory.CreateDirectory(rig.Layout.DownloadDirectory);
    WriteJournal(rig, "{ not json");
    var installer = rig.Installer();
    Assert.False(installer.Recover());
    var mover = new CountingMover();

    Assert.Throws<UpdateInstallException>(() => rig.Installer(mover).Install(rig.SecondStagedDirectory));
    Assert.Throws<UpdateInstallException>(() => rig.Installer(mover).RollBack());
    installer.CleanUp();

    Assert.Empty(mover.Calls);
    Assert.True(installer.HasPrevious);
    Assert.True(Directory.Exists(rig.Layout.DownloadDirectory));
    Assert.Equal(firstUpdate, rig.Current());

    File.Delete(Directory.GetFiles(rig.Layout.UpdateRoot, "swap.json.corrupt-*")[0]);
    installer.Install(rig.SecondStagedDirectory);
    Assert.Equal("second", rig.Current()["build.json"]);
  }

  [Fact]
  public void TheJournalStaysValidWhenTheInstallFolderIsMoved()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(7)).Install(rig.StagedDirectory));
    string moved = rig.Root + "-moved";
    Directory.Move(rig.Root, moved);
    try
    {
      var layout = new UpdateLayout(moved, HostOsDetector.Current());
      var installer = new UpdateInstaller(layout, rig.Log, new FileSystemUpdateMover(), _ => { });

      Assert.True(installer.Recover());

      Assert.Equal(rig.Original, UpdateRig.Snapshot(moved));
    }
    finally
    {
      Directory.Delete(moved, recursive: true);
    }
  }

  [Fact]
  public void AnUnfinishedUpdateBlocksInstallAndRollBackBeforeTouchingAnything()
  {
    using var rig = Prepare(true, out var firstUpdate);
    var installer = rig.Installer();
    Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(7)).Install(rig.SecondStagedDirectory));
    var displaced = UpdateRig.Snapshot(rig.NextDirectory);
    var previous = rig.Previous();
    var journal = File.ReadAllText(rig.Layout.JournalFile);

    Assert.Throws<UpdateInstallException>(() => installer.Install(rig.SecondStagedDirectory));
    Assert.Throws<UpdateInstallException>(installer.RollBack);

    Assert.Equal(displaced, UpdateRig.Snapshot(rig.NextDirectory));
    Assert.Equal(previous, rig.Previous());
    Assert.Equal(journal, File.ReadAllText(rig.Layout.JournalFile));
    Assert.True(installer.Recover());
    Assert.Equal(firstUpdate, rig.Current());
    installer.Install(rig.SecondStagedDirectory);
    Assert.Equal("second", rig.Current()["build.json"]);
  }

  [Fact]
  public void CleanUpDoesNothingWhileAnUpdateIsUnfinished()
  {
    using var rig = new UpdateRig();
    rig.Stage("new");
    Directory.CreateDirectory(rig.Layout.DownloadDirectory);
    Assert.Throws<SimulatedCrashException>(() => rig.Installer(new CrashingMover(7)).Install(rig.StagedDirectory));
    var installer = rig.Installer();

    installer.CleanUp();

    Assert.True(Directory.Exists(rig.Layout.DownloadDirectory));
    Assert.True(Directory.Exists(rig.Layout.StagingDirectory));
    Assert.NotEmpty(rig.Log.Warnings);

    installer.Recover();
    installer.CleanUp();
    Assert.False(Directory.Exists(rig.Layout.DownloadDirectory));
  }

  [Fact]
  public void CleanUpRemovesAStaleJournalTempFile()
  {
    using var rig = new UpdateRig();
    Directory.CreateDirectory(rig.Layout.UpdateRoot);
    string temp = rig.Layout.JournalFile + ".tmp";
    File.WriteAllText(temp, "{");

    rig.Installer().CleanUp();

    Assert.False(File.Exists(temp));
  }
}