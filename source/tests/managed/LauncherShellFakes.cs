using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

internal sealed class ThrowingProcessRunner : IProcessRunner
{
  private readonly Exception? _startError;
  private readonly Exception? _waitError;

  public ThrowingProcessRunner(Exception? startError, Exception? waitError)
  {
    _startError = startError;
    _waitError = waitError;
  }

  public IRunningProcess Start(ProcessLaunch launch) =>
    _startError is null ? new ThrowingWaitProcess(_waitError) : throw _startError;

  private sealed class ThrowingWaitProcess : IRunningProcess
  {
    private readonly Exception? _waitError;

    public ThrowingWaitProcess(Exception? waitError)
    {
      _waitError = waitError;
    }

    public bool HasExited => false;

    public int? ExitCode => null;

    public bool CanDetectWindow => false;

    public bool HasWindow => false;

    public Task<int> WaitForExitAsync(CancellationToken cancellationToken) =>
      _waitError is null ? Task.FromResult(0).WaitAsync(cancellationToken) : throw _waitError;

    public void CloseInput()
    {
      // Nothing runs.
    }

    public void Kill()
    {
      // Nothing runs.
    }

    public void Dispose()
    {
      // Nothing to release.
    }
  }
}

// Shell builders in the suite use this so no test owns a real 15 second timer.
internal static class ToastDelays
{
  public static Task Never(TimeSpan span, CancellationToken token) => Task.Delay(Timeout.Infinite, token);
}

internal sealed class NoticeRecorder
{
  public List<LaunchNotice> Notices { get; } = [];

  public void Record(LaunchNotice notice) => Notices.Add(notice);
}

internal static class ShellFixtures
{
  public static readonly string EngineFolder = Path.GetFullPath(Path.Combine("shell-engine", "bin"));

  public static readonly LaunchOptions NoOptions = new(false, false);

  public static readonly UserDataDirectory UserData =
    new(HostOs.Linux, name => name == "XDG_CONFIG_HOME" ? "/cfg" : null);

  // The launcher appends --log-file <path> to every launch; the path is pinned by its own test.
  public static string[] WithoutLog(IEnumerable<string> arguments)
  {
    var list = arguments.ToArray();
    Assert.True(list.Length >= 2 && list[^2] == "--log-file" && list[^1].EndsWith(".log", StringComparison.Ordinal), string.Join(" ", list));
    return list[..^2];
  }

  public static string ExpectedLog(string stem) => Path.Combine("/cfg", "ECS3D", "logs", stem + ".log");

  // An engine folder holding every executable except the ones named.
  public static EngineLocation EngineWithout(params EngineExecutable[] missing)
  {
    var present = Enum.GetValues<EngineExecutable>()
      .Where(executable => !missing.Contains(executable))
      .Select(executable => Path.Combine(EngineFolder, EngineExecutableNames.FileName(executable, HostOs.Linux)))
      .ToArray();
    return new EngineLocator(new FakeFileSystem(present), HostOs.Linux, EngineFolder).Locate(null);
  }

  public static LaunchCoordinator CoordinatorFor(
    EngineLocation engine,
    IProcessRunner runner,
    TimeSpan window,
    NoticeRecorder recorder) =>
    new(new EngineLauncher(runner, engine, UserData), new EarlyExitWatcher(UserData, window), recorder.Record);
}
