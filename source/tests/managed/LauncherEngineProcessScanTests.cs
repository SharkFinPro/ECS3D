using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public sealed class LauncherEngineProcessScanTests
{
  private sealed class FakeProcessList : IProcessList
  {
    private readonly ProcessEntry[] _entries;

    public FakeProcessList(params ProcessEntry[] entries) => _entries = entries;

    public IReadOnlyList<ProcessEntry> Snapshot() => _entries;
  }

  private static readonly string Install = Path.GetFullPath(Path.Combine(Path.GetTempPath(), "ecs3d"));

  private static ProcessEntry Entry(int id, string name, string? path) => new(id, name, path);

  [Fact]
  public void OnlyProcessesRunningFromTheInstallFolderAreReported()
  {
    var inside = Entry(1, "ECS3DEditor", Path.Combine(Install, "ECS3DEditor.exe"));
    var nested = Entry(2, "ECS3DServer", Path.Combine(Install, "sub", "ECS3DServer.exe"));
    var outside = Entry(3, "ECS3DClient", Path.Combine(Path.GetDirectoryName(Install)!, "other", "ECS3DClient.exe"));
    var sibling = Entry(4, "ECS3DEditor", Path.Combine(Install + "2", "ECS3DEditor.exe"));

    var found = EngineProcessScan.RunningFrom(new FakeProcessList(inside, nested, outside, sibling), Install, HostOs.Linux);

    Assert.Equal([inside, nested], found);
  }

  [Fact]
  public void AProcessWithAnUnreadablePathBlocksTheUpdate()
  {
    var unreadable = Entry(1, "ECS3DServer", null);

    var found = EngineProcessScan.RunningFrom(new FakeProcessList(unreadable), Install, HostOs.Linux);

    Assert.Equal([unreadable], found);
  }

  [Theory]
  [InlineData(HostOs.Windows, true)]
  [InlineData(HostOs.MacOs, true)]
  [InlineData(HostOs.Linux, false)]
  public void PathCaseMattersOnlyOnLinux(HostOs os, bool matches)
  {
    var entry = Entry(1, "ECS3DEditor", Path.Combine(Install.ToUpperInvariant(), "ECS3DEditor"));

    var found = EngineProcessScan.RunningFrom(new FakeProcessList(entry), Install, os);

    Assert.Equal(matches, found.Count == 1);
  }

  [Fact]
  public void CountsGroupProcessesByEngineExecutable()
  {
    var counts = EngineProcessCounts.Count(
    [
      Entry(1, "ECS3DEditor", null),
      Entry(2, "ECS3DEditor", null),
      Entry(3, "ECS3DClient", null),
      Entry(4, "ECS3DServer", null),
      Entry(5, "ECS3DServer", null),
      Entry(6, "ECS3DServer", null),
      Entry(7, "Unrelated", null),
    ]);

    Assert.Equal(new EngineProcessCounts(2, 1, 3), counts);
    Assert.Equal(6, counts.Total);
  }

  [Fact]
  public void ATrailingSeparatorOnTheInstallPathChangesNothing()
  {
    var inside = Entry(1, "ECS3DEditor", Path.Combine(Install, "ECS3DEditor"));

    var found = EngineProcessScan.RunningFrom(new FakeProcessList(inside), Install + Path.DirectorySeparatorChar, HostOs.Linux);

    Assert.Equal([inside], found);
  }

  [Fact]
  public void DotDotSegmentsAreResolvedBeforeComparing()
  {
    var viaDots = Entry(1, "ECS3DEditor", Path.Combine(Install, "sub", "..", "ECS3DEditor"));
    var escapes = Entry(2, "ECS3DEditor", Path.Combine(Install, "..", "ECS3DEditor"));

    var found = EngineProcessScan.RunningFrom(new FakeProcessList(viaDots, escapes), Install, HostOs.Linux);

    Assert.Equal([viaDots], found);
  }

  [Fact]
  public void AnInstallFolderAtADriveRootMatchesItsFiles()
  {
    if (!OperatingSystem.IsWindows())
    {
      return; // Drive roots only exist on Windows.
    }

    var inside = Entry(1, "ECS3DEditor", @"C:\ECS3DEditor.exe");
    var other = Entry(2, "ECS3DEditor", @"D:\ECS3DEditor.exe");

    var found = EngineProcessScan.RunningFrom(new FakeProcessList(inside, other), @"C:\", HostOs.Windows);

    Assert.Equal([inside], found);
  }

  [Fact]
  public void AnInstallFolderReachedThroughASymlinkMatches()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Creating symlinks needs elevation on Windows.
    }

    string real = Path.Combine(Path.GetTempPath(), "ecs3d-scan-" + Guid.NewGuid().ToString("N"));
    string link = real + "-link";
    Directory.CreateDirectory(real);
    Directory.CreateSymbolicLink(link, real);
    try
    {
      var viaReal = Entry(1, "ECS3DEditor", Path.Combine(real, "ECS3DEditor"));
      var viaLink = Entry(2, "ECS3DEditor", Path.Combine(link, "ECS3DEditor"));

      Assert.Equal([viaReal, viaLink], EngineProcessScan.RunningFrom(new FakeProcessList(viaReal, viaLink), link, HostOs.Linux));
      Assert.Equal([viaReal, viaLink], EngineProcessScan.RunningFrom(new FakeProcessList(viaReal, viaLink), real, HostOs.Linux));
    }
    finally
    {
      File.Delete(link);
      Directory.Delete(real);
    }
  }}
