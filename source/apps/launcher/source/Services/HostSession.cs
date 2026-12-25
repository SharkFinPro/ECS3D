using System;
using System.Globalization;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

// One hosted server at a time, owned by the launcher. The UI calls it from its own thread; Ended is raised
// from a thread-pool continuation, so a handler must marshal to the UI thread itself. Nothing stops the
// server on its own (not even disposal): quitting while hosting is the UI's prompt, so it reads IsRunning
// and IsStarting, and then waits for Stopping.
public sealed class HostSession
{
    private const string LocalHost = "127.0.0.1";

    private static readonly TimeSpan DefaultWindow = TimeSpan.FromSeconds(10);
    private static readonly TimeSpan DefaultPollInterval = TimeSpan.FromMilliseconds(200);
    private static readonly TimeSpan DefaultStopGrace = TimeSpan.FromSeconds(5);

    private readonly EngineLauncher _launcher;
    private readonly IPortProbe _probe;
    private readonly UserDataDirectory _userData;
    private readonly TimeProvider _clock;
    private readonly TimeSpan _window;
    private readonly TimeSpan _pollInterval;
    private readonly Func<TimeSpan, CancellationToken, Task> _delay;
    private readonly object _gate = new();

    private ActiveSession? _active;
    private CancellationTokenSource? _pending;
    private IRunningProcess? _pendingServer;

    public HostSession(EngineLauncher launcher, IPortProbe probe, UserDataDirectory userData)
        : this(launcher, probe, userData, TimeProvider.System, DefaultWindow, DefaultPollInterval, Task.Delay)
    {
    }

    public HostSession(
        EngineLauncher launcher,
        IPortProbe probe,
        UserDataDirectory userData,
        TimeProvider clock,
        TimeSpan window,
        TimeSpan pollInterval,
        Func<TimeSpan, CancellationToken, Task> delay)
    {
        _launcher = launcher;
        _probe = probe;
        _userData = userData;
        _clock = clock;
        _window = window;
        _pollInterval = pollInterval;
        _delay = delay;
    }

    // Raised when the server exits on its own, with any exit code. Not raised by Stop. Handlers must not
    // throw: the exception would fault an unobserved task and skip later handlers.
    public event Action<HostSessionEnd>? Ended;

    // How long a stopped server has to shut itself down before it is killed.
    public TimeSpan StopGrace { get; init; } = DefaultStopGrace;

    // Completes once the servers this session stopped, or was told to start after, have exited or been killed.
    public Task Stopping { get; private set; } = Task.CompletedTask;

    // A start waits for an earlier session's server to let go of its port.
    public void StartAfter(Task earlierStop) => Stopping = Task.WhenAll(Stopping, earlierStop);

    // True while StartAsync is waiting for the server; Stop cancels it.
    public bool IsStarting
    {
        get
        {
            lock (_gate)
            {
                return _pending is not null;
            }
        }
    }

    public bool IsRunning
    {
        get
        {
            lock (_gate)
            {
                return _active is not null;
            }
        }
    }

    public int? Port
    {
        get
        {
            lock (_gate)
            {
                return _active?.Port;
            }
        }
    }

    public string? DisplayName
    {
        get
        {
            lock (_gate)
            {
                return _active?.DisplayName;
            }
        }
    }

    public TimeSpan Uptime
    {
        get
        {
            lock (_gate)
            {
                return _active is null ? TimeSpan.Zero : _clock.GetUtcNow() - _active.StartedAt;
            }
        }
    }

    public async Task<HostStartResult> StartAsync(
        string projectFolder,
        string displayName,
        int port,
        CancellationToken cancellationToken)
    {
        CancellationTokenSource start;
        lock (_gate)
        {
            if (_active is not null || _pending is not null)
            {
                return HostStartResult.Of(
                    HostStartKind.AlreadyRunning,
                    "A game is already being hosted. Stop it before hosting another.");
            }

            start = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            _pending = start;
        }

        try
        {
            return await StartCoreAsync(projectFolder, displayName, port, start);
        }
        finally
        {
            lock (_gate)
            {
                if (ReferenceEquals(_pending, start))
                {
                    _pending = null;
                    _pendingServer = null;
                }
            }

            start.Dispose();
        }
    }

    // Ends the running session, or cancels a start in progress. A running server is asked to shut down and is
    // killed only after StopGrace; Stopping tracks that without blocking the caller. The server a pending start
    // launched is killed here, not by the start's continuation, which may never run once the caller quits.
    // Returns false when there was neither. Never raises Ended.
    public bool Stop()
    {
        ActiveSession? session;
        IRunningProcess? launched = null;
        lock (_gate)
        {
            session = _active;
            _active = null;
            if (session is null)
            {
                _pending?.Cancel();
                launched = _pendingServer;
            }
        }

        if (session is null)
        {
            launched?.Kill();
            return launched is not null || IsStarting;
        }

        // The watch is cancelled first, so it neither reports this exit nor touches the process being stopped.
        session.Cancel.Cancel();
        Stopping = Task.WhenAll(Stopping, StopServerAsync(session.Process));
        return true;
    }

    private async Task StopServerAsync(IRunningProcess server)
    {
        try
        {
            await server.StopAsync(StopGrace, _clock).ConfigureAwait(false);
        }
        catch (Exception exception) when (exception is not OperationCanceledException)
        {
            // A server that cannot be stopped ends with the launcher, and a later start reports its busy port.
        }
        finally
        {
            server.Dispose();
        }
    }

    // Returns an error message, or null when the window was started.
    public string? OpenAnotherWindow()
    {
        var port = Port;
        if (port is null)
        {
            return "No game is being hosted.";
        }

        var result = _launcher.JoinGame(LocalHost, port.Value);
        result.Process?.Dispose();
        return result.Error;
    }

    private async Task<HostStartResult> StartCoreAsync(
        string projectFolder,
        string displayName,
        int port,
        CancellationTokenSource start)
    {
        var cancellationToken = start.Token;
        var portCheck = await CheckPortIsFreeAsync(port, cancellationToken);
        if (portCheck is not null)
        {
            return portCheck;
        }

        var log = _userData.HostedServerLogFile(projectFolder, port);
        var launch = _launcher.StartServer(projectFolder, port);
        if (!launch.Succeeded)
        {
            return HostStartResult.Of(HostStartKind.LaunchFailed, launch.Error);
        }

        var server = launch.Process!;
        bool stopRequested;
        lock (_gate)
        {
            _pendingServer = server;
            stopRequested = start.IsCancellationRequested;
        }

        if (stopRequested)
        {
            server.Kill();
        }

        var failure = await WaitUntilListeningAsync(server, port, log, cancellationToken);
        if (failure is not null)
        {
            return failure;
        }

        var session = new ActiveSession(server, displayName, port, _clock.GetUtcNow(), log);
        var token = session.Cancel.Token;
        bool cancelled;
        lock (_gate)
        {
            cancelled = start.IsCancellationRequested;
            if (!cancelled)
            {
                _active = session;
                _pending = null;
                _pendingServer = null;
            }
        }

        if (cancelled)
        {
            server.Kill();
            server.Dispose();
            return CancelledResult();
        }

        WatchAsync(session, token).Forget();
        return OpenHostWindow(session, port);
    }

    // Null when the port is free. The server exits with one generic failure code whatever went wrong, so a
    // port that already answers before we start anything is the only way to give port-in-use its own message.
    private async Task<HostStartResult?> CheckPortIsFreeAsync(int port, CancellationToken cancellationToken)
    {
        try
        {
            await Stopping.WaitAsync(cancellationToken);
            if (!await _probe.AcceptsConnectionAsync(LocalHost, port, cancellationToken))
            {
                return null;
            }
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            return CancelledResult();
        }

        return HostStartResult.Of(
            HostStartKind.PortInUse,
            $"Port {port} is already in use; choose another port in Settings.");
    }

    // A failed game window leaves the server running: others may still join, and the UI can retry.
    private HostStartResult OpenHostWindow(ActiveSession session, int port)
    {
        var window = _launcher.JoinGame(LocalHost, port);
        window.Process?.Dispose();

        int? exitCode;
        lock (_gate)
        {
            exitCode = session.ExitCode;
        }

        if (exitCode is not null)
        {
            return ServerExitedResult(exitCode.Value, session.LogPath);
        }

        return window.Succeeded
            ? HostStartResult.Of(HostStartKind.Started, null)
            : HostStartResult.Of(HostStartKind.StartedWithoutWindow, window.Error);
    }

    private static HostStartResult CancelledResult() =>
        HostStartResult.Of(HostStartKind.Cancelled, "Starting the server was cancelled.");

    // Null when the server is listening; otherwise the failure, with the server already cleaned up.
    // Any other exception from the probe or the delay kills the server too and propagates.
    private async Task<HostStartResult?> WaitUntilListeningAsync(
        IRunningProcess server,
        int port,
        string log,
        CancellationToken cancellationToken)
    {
        var begun = _clock.GetTimestamp();
        try
        {
            while (true)
            {
                if (server.HasExited)
                {
                    return ServerExited(server, log);
                }

                if (await _probe.AcceptsConnectionAsync(LocalHost, port, cancellationToken))
                {
                    return server.HasExited ? ServerExited(server, log) : null;
                }

                if (_clock.GetElapsedTime(begun) >= _window)
                {
                    return TimedOut(server, log);
                }

                await _delay(_pollInterval, cancellationToken);
            }
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            server.Kill();
            server.Dispose();
            return CancelledResult();
        }
        catch (Exception)
        {
            server.Kill();
            server.Dispose();
            throw;
        }
    }

    private static HostStartResult ServerExited(IRunningProcess server, string log)
    {
        var code = server.ExitCode ?? -1;
        server.Dispose();
        return ServerExitedResult(code, log);
    }

    private static HostStartResult ServerExitedResult(int code, string log)
    {
        return new HostStartResult(
            HostStartKind.ServerExited,
            $"The server exited with code {code.ToString(CultureInfo.InvariantCulture)}. See {log}.",
            log);
    }

    private HostStartResult TimedOut(IRunningProcess server, string log)
    {
        server.Kill();
        server.Dispose();
        var count = (int)Math.Round(_window.TotalSeconds);
        var unit = count == 1 ? "second" : "seconds";
        var seconds = count.ToString(CultureInfo.InvariantCulture);
        return new HostStartResult(
            HostStartKind.TimedOut,
            $"The server did not start listening within {seconds} {unit}. See {log}.",
            log);
    }

    // Owns the process once the session is published and disposes it on exit, unless Stop took it over.
    private async Task WatchAsync(ActiveSession session, CancellationToken token)
    {
        int code;
        try
        {
            code = await session.Process.WaitForExitAsync(token);
        }
        catch (OperationCanceledException)
        {
            return;
        }

        bool stillActive;
        lock (_gate)
        {
            stillActive = ReferenceEquals(_active, session);
            if (stillActive)
            {
                _active = null;
                session.ExitCode = code;
            }
        }

        if (stillActive)
        {
            session.Process.Dispose();
            Ended?.Invoke(new HostSessionEnd(code, session.LogPath));
        }
    }

    private sealed class ActiveSession
    {
        public ActiveSession(
            IRunningProcess process,
            string displayName,
            int port,
            DateTimeOffset startedAt,
            string logPath)
        {
            LogPath = logPath;
            Process = process;
            DisplayName = displayName;
            Port = port;
            StartedAt = startedAt;
        }

        public IRunningProcess Process { get; }

        public string DisplayName { get; }

        public int Port { get; }

        public DateTimeOffset StartedAt { get; }

        public string LogPath { get; }

        public CancellationTokenSource Cancel { get; } = new();

        // Set under the host's lock when the server exits by itself.
        public int? ExitCode { get; set; }
    }
}
