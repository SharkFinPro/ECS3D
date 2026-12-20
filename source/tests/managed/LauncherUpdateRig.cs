using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

internal sealed class UpdateRig : IDisposable
{
  public UpdateRig()
  {
    Root = Path.Combine(Path.GetTempPath(), "ecs3d-update-" + Guid.NewGuid().ToString("N"));
    Layout = new UpdateLayout(Root, HostOsDetector.Current());
    Directory.CreateDirectory(Path.Combine(Root, "sub"));
    File.WriteAllText(Path.Combine(Root, "build.json"), "old-build");
    File.WriteAllText(Path.Combine(Root, Layout.LauncherFileName), "old-launcher");
    File.WriteAllText(Path.Combine(Root, "a.txt"), "old-a");
    File.WriteAllText(Path.Combine(Root, "old-only.txt"), "old-only");
    File.WriteAllText(Path.Combine(Root, "sub", "nested.txt"), "old-nested");
    Original = Snapshot(Root);
  }

  public string Root { get; }

  public UpdateLayout Layout { get; }

  public RecordingLauncherLog Log { get; } = new();

  public IReadOnlyDictionary<string, string> Original { get; }

  public string StagedDirectory => Path.Combine(Layout.StagingDirectory, "pkg");

  public string SecondStagedDirectory => Path.Combine(Layout.StagingDirectory, "pkg2");

  public string NextDirectory => Path.Combine(Layout.UpdateRoot, "previous.next");

  public UpdateInstaller Installer(IUpdateMover? mover = null, Action<TimeSpan>? sleep = null) =>
    new(Layout, Log, mover ?? new FileSystemUpdateMover(), sleep ?? (_ => { }));

  public string Stage(string marker, string folder = "pkg")
  {
    string staged = Path.Combine(Layout.StagingDirectory, Path.GetFileName(folder));
    Directory.CreateDirectory(Path.Combine(staged, "newdir"));
    File.WriteAllText(Path.Combine(staged, "build.json"), marker);
    File.WriteAllText(Path.Combine(staged, Layout.LauncherFileName), marker + "-launcher");
    File.WriteAllText(Path.Combine(staged, "a.txt"), marker + "-a");
    File.WriteAllText(Path.Combine(staged, "extra.txt"), marker + "-extra");
    File.WriteAllText(Path.Combine(staged, "newdir", "x.txt"), marker + "-x");
    return staged;
  }

  public IReadOnlyDictionary<string, string> Current() => Snapshot(Root);

  public IReadOnlyDictionary<string, string> Previous() => Snapshot(Layout.PreviousDirectory);

  // Installs a first update, so the original install becomes the saved previous version.
  public IReadOnlyDictionary<string, string> InstallFirst()
  {
    Installer().Install(Stage("first"));
    return Current();
  }

  // Asserts a settled state: no journal, no leftovers, and the saved previous version is as expected (null for none).
  public void AssertSettled(IReadOnlyDictionary<string, string> install, IReadOnlyDictionary<string, string>? previous)
  {
    Assert.Equal(install, Current());
    Assert.False(File.Exists(Layout.JournalFile));
    Assert.False(Directory.Exists(NextDirectory));
    Assert.False(Directory.Exists(Path.Combine(Layout.UpdateRoot, "rolledback")));
    Assert.Equal(previous is not null, Installer().HasPrevious);
    if (previous is not null)
    {
      Assert.Equal(previous, Previous());
    }
  }

  public static IReadOnlyDictionary<string, string> Snapshot(string directory)
  {
    var result = new SortedDictionary<string, string>(StringComparer.Ordinal);
    foreach (string path in Directory.EnumerateFileSystemEntries(directory, "*", SearchOption.AllDirectories))
    {
      string relative = Path.GetRelativePath(directory, path).Replace('\\', '/');
      if (relative == UpdateLayout.FolderName || relative.StartsWith(UpdateLayout.FolderName + "/", StringComparison.Ordinal))
      {
        continue;
      }

      result[relative] = File.Exists(path) ? File.ReadAllText(path) : "<dir>";
    }

    return result;
  }

  public void Dispose()
  {
    if (Directory.Exists(Root))
    {
      Directory.Delete(Root, recursive: true);
    }
  }
}

internal sealed class CountingMover : IUpdateMover
{
  private readonly IUpdateMover _inner = new FileSystemUpdateMover();

  public List<(string Source, string Destination)> Calls { get; } = [];

  public void Move(string source, string destination)
  {
    Calls.Add((source, destination));
    _inner.Move(source, destination);
  }
}

internal sealed class FailingMover : IUpdateMover
{
  private readonly IUpdateMover _inner = new FileSystemUpdateMover();
  private readonly int _firstFailure;
  private readonly int _failures;
  private int _calls;

  public FailingMover(int firstFailure, int failures)
  {
    _firstFailure = firstFailure;
    _failures = failures;
  }

  public int Calls => _calls;

  public void Move(string source, string destination)
  {
    _calls++;
    if (_calls >= _firstFailure && _calls < _firstFailure + _failures)
    {
      throw new IOException("simulated move failure");
    }

    _inner.Move(source, destination);
  }
}

// Crashes on its Nth call, either before the move happens or right after it completed.
internal sealed class CrashingMover : IUpdateMover
{
  private readonly IUpdateMover _inner = new FileSystemUpdateMover();
  private readonly int _crashOn;
  private readonly bool _after;
  private int _calls;

  public CrashingMover(int crashOn) : this(crashOn, false)
  {
  }

  public CrashingMover(int crashOn, bool after)
  {
    _crashOn = crashOn;
    _after = after;
  }

  public void Move(string source, string destination)
  {
    bool crash = ++_calls == _crashOn;
    if (crash && !_after)
    {
      throw new SimulatedCrashException();
    }

    _inner.Move(source, destination);
    if (crash)
    {
      throw new SimulatedCrashException();
    }
  }
}

// Runs a hook once its Nth move has completed.
internal sealed class HookMover : IUpdateMover
{
  private readonly IUpdateMover _inner = new FileSystemUpdateMover();
  private readonly int _after;
  private readonly Action _hook;
  private int _calls;

  public HookMover(int after, Action hook)
  {
    _after = after;
    _hook = hook;
  }

  public void Move(string source, string destination)
  {
    _inner.Move(source, destination);
    if (++_calls == _after)
    {
      _hook();
    }
  }
}

// Move counts of the swap itself, leaving out the final move that files the old package away as the previous one.
internal static class UpdateMoveCounts
{
  public static int Install(bool withPrevious)
  {
    using var rig = new UpdateRig();
    if (withPrevious)
    {
      rig.InstallFirst();
    }

    var mover = new CountingMover();
    rig.Stage("second", "pkg2");
    rig.Installer(mover).Install(rig.SecondStagedDirectory);
    return mover.Calls.Count - 1;
  }

  public static int RollBack()
  {
    using var rig = new UpdateRig();
    rig.InstallFirst();
    var mover = new CountingMover();
    rig.Installer(mover).RollBack();
    return mover.Calls.Count;
  }
}
public sealed class SimulatedCrashException : Exception
{
}

// Fails every move with an exception no update code expects.
internal sealed class ThrowingMover(Exception failure) : IUpdateMover
{
  public void Move(string source, string destination) => throw failure;
}