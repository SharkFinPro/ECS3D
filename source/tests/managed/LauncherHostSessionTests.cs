using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherHostSessionTests
{
  private const string Folder = "projects/coin-rush";

  private sealed class Rig
  {
    public Rig(TimeSpan window)
    {
      var engine = Path.GetFullPath("engine");
      var files = Enum.GetValues<EngineExecutable>()
        .Select(item => Path.Combine(engine, EngineExecutableNames.FileName(item, HostOs.Linux)))
        .ToArray();
      var location = new EngineLocator(new FakeFileSystem(files), HostOs.Linux, engine).Locate(engine);
      UserData = new UserDataDirectory(HostOs.Linux, name => name == "XDG_CONFIG_HOME" ? "cfg" : null);
      Session = new HostSession(
        new EngineLauncher(Runner, location, UserData),
        Probe,
        UserData,
        Clock,
        window,
        TimeSpan.FromMilliseconds(200),
        (span, _) =>
        {
          Clock.Advance(span);
          DelayLaunchCounts.Add(Runner.Launches.Count);
          OnDelay?.Invoke();
          return Task.CompletedTask;
        })
      {
        StopGrace = TimeSpan.FromMinutes(1),
      };
    }

    public RecordingProcessRunner Runner { get; } = new();

    public FakePortProbe Probe { get; } = new();

    public FakeClock Clock { get; } = new();

    public UserDataDirectory UserData { get; }

    public HostSession Session { get; }

    public List<int> DelayLaunchCounts { get; } = [];

    public Action? OnDelay { get; set; }

    // The server starts listening during the first wait.
    public Rig ListenAfterFirstWait()
    {
      OnDelay = () => Probe.Accepts = true;
      return this;
    }

    public Task<HostStartResult> StartAsync(int port, CancellationToken cancellationToken) =>
      Session.StartAsync(Folder, "Coin Rush", port, cancellationToken);

    public Task<HostStartResult> StartAsync() => StartAsync(3001, CancellationToken.None);
  }

  private static Rig NewRig() => new(TimeSpan.FromSeconds(10));

  // The argument after --log-file is the full form of the path the session reports.
  private static string LogPassedTo(ProcessLaunch server)
  {
    Assert.Equal("--log-file", server.Arguments[^2]);
    var expected = Path.Combine("cfg", "ECS3D", "logs", "server-coin-rush-3001.log");
    Assert.Equal(Path.GetFullPath(expected), server.Arguments[^1]);
    return expected;
  }

  [Fact]
  public async Task ServerAndClientGetTheirArgumentListsAndTheClientWaitsForTheProbe()
  {
    var rig = NewRig().ListenAfterFirstWait();

    var result = await rig.StartAsync();

    Assert.Equal(HostStartKind.Started, result.Kind);
    Assert.Equal(2, rig.Runner.Launches.Count);
    var server = rig.Runner.Launches[0];
    Assert.Equal(new[] { "--project", Folder, "--port", "3001", "--control-stdin" }, ShellFixtures.WithoutLog(server.Arguments));
    Assert.True(server.HideWindow);
    var client = rig.Runner.Launches[1];
    Assert.Equal(new[] { "--host", "127.0.0.1", "--port", "3001" }, client.Arguments);
    Assert.False(client.HideWindow);
    Assert.Contains("ECS3DClient", client.FileName);
    Assert.NotEmpty(rig.DelayLaunchCounts);
    Assert.All(rig.DelayLaunchCounts, count => Assert.Equal(1, count));
  }

  [Fact]
  public async Task PortThatAlreadyAnswersFailsWithoutStartingAServer()
  {
    var rig = NewRig();
    rig.Probe.Accepts = true;

    var result = await rig.StartAsync();

    Assert.Equal(HostStartKind.PortInUse, result.Kind);
    Assert.Contains("3001 is already in use", result.Message);
    Assert.Contains("Settings", result.Message);
    Assert.Empty(rig.Runner.Launches);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task OnlyOneSessionRunsAtATime()
  {
    var rig = NewRig().ListenAfterFirstWait();
    await rig.StartAsync();
    var probeCalls = rig.Probe.Calls;

    var second = await rig.StartAsync(3002, CancellationToken.None);

    Assert.Equal(HostStartKind.AlreadyRunning, second.Kind);
    Assert.False(second.Succeeded);
    Assert.Equal(2, rig.Runner.Launches.Count);
    Assert.Equal(probeCalls, rig.Probe.Calls);
    Assert.False(rig.Runner.Processes[0].Killed);
    Assert.True(rig.Session.IsRunning);
    Assert.Equal(3001, rig.Session.Port);
  }

  [Fact]
  public async Task ServerExitingDuringStartupFailsWithCodeAndLogAndNoClient()
  {
    var rig = NewRig();
    rig.OnDelay = () => rig.Runner.Processes[0].Exit(7);

    var result = await rig.StartAsync();

    var log = LogPassedTo(rig.Runner.Launches[0]);
    Assert.Equal(HostStartKind.ServerExited, result.Kind);
    Assert.Contains("code 7", result.Message);
    Assert.Contains(log, result.Message);
    Assert.Equal(log, result.LogPath);
    Assert.Single(rig.Runner.Launches);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task StartupWindowRunningOutKillsTheServer()
  {
    var rig = new Rig(TimeSpan.FromSeconds(1));

    var result = await rig.StartAsync();

    Assert.Equal(HostStartKind.TimedOut, result.Kind);
    Assert.Contains("within 1 second.", result.Message);
    Assert.Equal(LogPassedTo(rig.Runner.Launches[0]), result.LogPath);
    Assert.Contains(result.LogPath!, result.Message);
    Assert.True(rig.Runner.Processes[0].Killed);
    Assert.Single(rig.Runner.Launches);
    Assert.False(rig.Session.IsRunning);
    Assert.Equal(5, rig.DelayLaunchCounts.Count);
  }

  [Fact]
  public async Task CancellingTheStartKillsTheServer()
  {
    var rig = NewRig();
    using var cancel = new CancellationTokenSource();
    rig.OnDelay = cancel.Cancel;

    var result = await rig.StartAsync(3001, cancel.Token);

    Assert.Equal(HostStartKind.Cancelled, result.Kind);
    Assert.True(rig.Runner.Processes[0].Killed);
    Assert.Single(rig.Runner.Launches);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task CancellingDuringThePortCheckReturnsCancelled()
  {
    var rig = NewRig();
    using var cancel = new CancellationTokenSource();
    await cancel.CancelAsync();

    var result = await rig.StartAsync(3001, cancel.Token);

    Assert.Equal(HostStartKind.Cancelled, result.Kind);
    Assert.Empty(rig.Runner.Launches);
    Assert.False(rig.Session.IsStarting);
  }

  [Fact]
  public async Task StopDuringStartupCancelsTheStartAndKillsTheServer()
  {
    var rig = NewRig();
    var starting = false;
    var stopped = false;
    rig.OnDelay = () =>
    {
      starting = rig.Session.IsStarting;
      stopped = rig.Session.Stop();
    };

    var result = await rig.StartAsync();

    Assert.True(starting);
    Assert.True(stopped);
    Assert.Equal(HostStartKind.Cancelled, result.Kind);
    Assert.True(rig.Runner.Processes[0].Killed);
    Assert.False(rig.Session.IsStarting);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task StopDuringStartupKillsTheServerBeforeTheStartContinues()
  {
    var rig = NewRig();
    bool? killedWhenStopReturned = null;
    rig.OnDelay = () =>
    {
      rig.Session.Stop();
      killedWhenStopReturned ??= rig.Runner.Processes[0].Killed;
    };

    await rig.StartAsync();

    Assert.True(killedWhenStopReturned);
  }

  [Fact]
  public async Task AProbeFailureKillsTheServerAndPropagates()
  {
    var rig = NewRig();
    rig.OnDelay = () => rig.Probe.Failure = new InvalidOperationException("probe broke");

    await Assert.ThrowsAsync<InvalidOperationException>(() => rig.StartAsync());

    Assert.True(rig.Runner.Processes[0].Killed);
    Assert.False(rig.Session.IsStarting);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task ServerDyingWhileTheHostWindowOpensIsReportedAsExited()
  {
    var rig = NewRig().ListenAfterFirstWait();
    rig.Runner.FailFor = launch =>
    {
      if (launch.FileName.Contains("ECS3DClient"))
      {
        rig.Runner.Processes[0].Exit(9);
      }

      return null;
    };

    var result = await rig.StartAsync();

    Assert.Equal(HostStartKind.ServerExited, result.Kind);
    Assert.Contains("code 9", result.Message);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task ServerFailingToLaunchIsReported()
  {
    var rig = NewRig();
    rig.Runner.FailFor = launch => launch.FileName.Contains("ECS3DServer") ? "no permission" : null;

    var result = await rig.StartAsync();

    Assert.Equal(HostStartKind.LaunchFailed, result.Kind);
    Assert.Contains("no permission", result.Message);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task ClientFailingToLaunchKeepsTheServerRunning()
  {
    var rig = NewRig().ListenAfterFirstWait();
    rig.Runner.FailFor = launch => launch.FileName.Contains("ECS3DClient") ? "no display" : null;

    var result = await rig.StartAsync();

    Assert.Equal(HostStartKind.StartedWithoutWindow, result.Kind);
    Assert.True(result.Succeeded);
    Assert.Contains("no display", result.Message);
    Assert.True(rig.Session.IsRunning);
    Assert.False(rig.Runner.Processes[0].Killed);
  }

  [Fact]
  public async Task ServerExitWhileRunningRaisesEndedWithCodeAndLog()
  {
    var rig = NewRig().ListenAfterFirstWait();
    var ended = new TaskCompletionSource<HostSessionEnd>();
    rig.Session.Ended += end => ended.TrySetResult(end);
    await rig.StartAsync();

    rig.Runner.Processes[0].Exit(3);

    var end = await ended.Task.WaitAsync(TimeSpan.FromSeconds(5));
    Assert.Equal(3, end.ExitCode);
    Assert.Equal(LogPassedTo(rig.Runner.Launches[0]), end.LogPath);
    Assert.False(rig.Session.IsRunning);
  }

  [Fact]
  public async Task StopEndsTheServerWithoutReportingACrash()
  {
    var rig = NewRig().ListenAfterFirstWait();
    var endedCount = 0;
    rig.Session.Ended += _ => Interlocked.Increment(ref endedCount);
    await rig.StartAsync();
    rig.Runner.Processes[0].ExitsOnInputClose = false;

    var stopped = rig.Session.Stop();
    // The fake's continuations run inline, so a watch still registered would raise Ended inside Exit.
    rig.Runner.Processes[0].Exit(1);
    await rig.Session.Stopping;

    Assert.True(stopped);
    Assert.True(rig.Runner.Processes[0].InputClosed);
    Assert.False(rig.Session.IsRunning);
    Assert.Equal(0, endedCount);
    Assert.False(rig.Session.Stop());
  }

  [Fact]
  public async Task StopAsksTheServerToShutDownAndDoesNotKillOneThatDoes()
  {
    var rig = NewRig().ListenAfterFirstWait();
    await rig.StartAsync();

    rig.Session.Stop();
    await rig.Session.Stopping;

    var server = rig.Runner.Processes[0];
    Assert.True(server.InputClosed);
    Assert.False(server.Killed);
    Assert.Equal(1, server.DisposeCount);
  }

  [Fact]
  public async Task StopKillsAServerStillRunningAfterTheGraceAndWaitsForItToBeGone()
  {
    var rig = NewRig().ListenAfterFirstWait();
    await rig.StartAsync();
    var server = rig.Runner.Processes[0];
    server.ExitsOnInputClose = false;
    rig.Clock.ManualTimers = true;

    rig.Session.Stop();

    Assert.True(server.InputClosed);
    Assert.False(server.Killed);
    var grace = Assert.Single(rig.Clock.Timers);
    Assert.Equal(rig.Session.StopGrace, grace.DueTime);
    grace.Fire();
    Assert.True(SpinWait.SpinUntil(() => rig.Clock.Timers.Count == 2, TimeSpan.FromSeconds(30)));
    Assert.True(server.Killed);
    Assert.False(rig.Session.Stopping.IsCompleted);
    Assert.Equal(0, server.DisposeCount);
    server.Exit(1);
    await rig.Session.Stopping.WaitAsync(TimeSpan.FromSeconds(30));
    Assert.Equal(1, server.DisposeCount);
  }

  [Fact]
  public async Task AKilledServerThatNeverExitsIsGivenUpOnAfterTheKillWait()
  {
    var rig = NewRig().ListenAfterFirstWait();
    await rig.StartAsync();
    var server = rig.Runner.Processes[0];
    server.ExitsOnInputClose = false;
    rig.Clock.ManualTimers = true;
    rig.Session.Stop();
    Assert.Single(rig.Clock.Timers).Fire();
    Assert.True(SpinWait.SpinUntil(() => rig.Clock.Timers.Count == 2, TimeSpan.FromSeconds(30)));

    var killWait = rig.Clock.Timers.Last();
    Assert.Equal(ProcessStop.KillWait, killWait.DueTime);
    killWait.Fire();

    await rig.Session.Stopping.WaitAsync(TimeSpan.FromSeconds(30));
    Assert.Equal(1, server.DisposeCount);
  }

  [Fact]
  public async Task AStartRightAfterStopWaitsForTheOldServerToExit()
  {
    var rig = NewRig().ListenAfterFirstWait();
    await rig.StartAsync();
    var old = rig.Runner.Processes[0];
    old.ExitsOnInputClose = false;
    rig.Session.Stop();
    rig.Probe.Accepts = false;
    var probeCalls = rig.Probe.Calls;

    var second = rig.StartAsync();

    Assert.False(second.IsCompleted);
    Assert.Equal(probeCalls, rig.Probe.Calls);
    old.Exit(0);
    Assert.Equal(HostStartKind.Started, (await second.WaitAsync(TimeSpan.FromSeconds(5))).Kind);
  }

  [Fact]
  public async Task UptimeComesFromTheClock()
  {
    var rig = NewRig().ListenAfterFirstWait();
    Assert.Equal(TimeSpan.Zero, rig.Session.Uptime);
    await rig.StartAsync();
    Assert.Equal("Coin Rush", rig.Session.DisplayName);

    rig.Clock.Advance(TimeSpan.FromSeconds(90));

    Assert.Equal(TimeSpan.FromSeconds(90), rig.Session.Uptime);
    rig.Session.Stop();
    Assert.Equal(TimeSpan.Zero, rig.Session.Uptime);
    Assert.Null(rig.Session.Port);
  }

  [Fact]
  public async Task OpenAnotherWindowJoinsLocallyOnlyWhileHosting()
  {
    var rig = NewRig().ListenAfterFirstWait();

    Assert.NotNull(rig.Session.OpenAnotherWindow());
    Assert.Empty(rig.Runner.Launches);

    await rig.StartAsync();
    var extra = rig.Session.OpenAnotherWindow();

    Assert.Null(extra);
    Assert.Equal(3, rig.Runner.Launches.Count);
    Assert.Equal(new[] { "--host", "127.0.0.1", "--port", "3001" }, rig.Runner.Launches[2].Arguments);
  }

  [Fact]
  public async Task TcpPortProbeSeesAListenerAndNotAClosedPort()
  {
    var listener = new TcpListener(IPAddress.Loopback, 0);
    listener.Start();
    var port = ((IPEndPoint)listener.LocalEndpoint).Port;
    var probe = new TcpPortProbe(TimeSpan.FromSeconds(2));
    try
    {
      Assert.True(await probe.AcceptsConnectionAsync("127.0.0.1", port, CancellationToken.None));
    }
    finally
    {
      listener.Stop();
    }

    Assert.False(await probe.AcceptsConnectionAsync("127.0.0.1", port, CancellationToken.None));
  }
}
