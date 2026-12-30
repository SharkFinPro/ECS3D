using System;
using System.ComponentModel;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

// Starts engine processes and reports a failed start or an early exit through the notify callback.
// The processes are independent: nothing here waits on one past the watch window or kills one.
public sealed class LaunchCoordinator
{
    private static readonly TimeSpan WindowPollInterval = TimeSpan.FromMilliseconds(200);

    // The editor shows its window before it has loaded and connected, so it can still fail right after.
    private static readonly TimeSpan WindowSettleTime = TimeSpan.FromSeconds(3);

    private readonly EngineLauncher _launcher;
    private readonly EarlyExitWatcher _watcher;
    private readonly Action<LaunchNotice> _notify;
    private readonly RunningEditors? _editors;
    private readonly Func<TimeSpan, CancellationToken, Task> _delay;

    // When editors is given, a project's editor stays tracked until its process exits.
    public LaunchCoordinator(EngineLauncher launcher, EarlyExitWatcher watcher, Action<LaunchNotice> notify)
        : this(launcher, watcher, notify, null)
    {
    }

    public LaunchCoordinator(
        EngineLauncher launcher,
        EarlyExitWatcher watcher,
        Action<LaunchNotice> notify,
        RunningEditors? editors)
        : this(launcher, watcher, notify, editors, Task.Delay)
    {
    }

    public LaunchCoordinator(
        EngineLauncher launcher,
        EarlyExitWatcher watcher,
        Action<LaunchNotice> notify,
        RunningEditors? editors,
        Func<TimeSpan, CancellationToken, Task> delay)
    {
        _launcher = launcher;
        _watcher = watcher;
        _notify = notify;
        _editors = editors;
        _delay = delay;
    }

    // Raised once per editor that comes up: when it is still running a settle time after its window appeared, or
    // when the watch window ends first with it running. Where no window can be seen, only the latter.
    public event Action<IRunningProcess>? EditorOpened;

    // Bracket every launch that started; WatchEnded follows the notice about it. All three may come on any thread.
    public event Action<IRunningProcess>? WatchStarted;

    public event Action<IRunningProcess>? WatchEnded;

    // The returned task ends when the watch window does; callers that do not care may drop it.
    public Task OpenProjectAsync(string projectFolder, LaunchOptions options) =>
        ReportAsync(
            () => _launcher.OpenProject(projectFolder, options),
            process => WatchEditorAsync(process, options),
            projectFolder);

    public Task ExploreEngineAsync(LaunchOptions options) =>
        ReportAsync(() => _launcher.ExploreEngine(options), process => WatchEditorAsync(process, options), null);

    public Task PlayProjectAsync(string projectFolder) =>
        LaunchClientAsync(() => _launcher.PlayProject(projectFolder), CancellationToken.None);

    public Task JoinGameAsync(string address, int port) =>
        LaunchClientAsync(() => _launcher.JoinGame(address, port), CancellationToken.None);

    // For a client the caller starts itself. Cancelling ends the watch without a notice.
    public Task LaunchClientAsync(Func<LaunchResult> start, CancellationToken cancellationToken) =>
        ReportAsync(start, process => WatchClientAsync(process, cancellationToken), null);

    private Task<EarlyExitResult> WatchClientAsync(IRunningProcess process, CancellationToken cancellationToken) =>
        _watcher.WatchAsync(process, EngineExecutable.Client, cancellationToken);

    private async Task<EarlyExitResult> WatchEditorAsync(IRunningProcess process, LaunchOptions options)
    {
        // The editor's console window belongs to its process and would pass for the editor's own window.
        var lookForWindow = process.CanDetectWindow && !options.EditorConsole;
        using var watchOver = new CancellationTokenSource();
        var opened = false;
        void Open()
        {
            if (!opened)
            {
                opened = true;
                EditorOpened?.Invoke(process);
            }
        }

        var watch = _watcher.WatchAsync(process, EngineExecutable.Editor, CancellationToken.None);
        var look = lookForWindow ? AwaitWindowAsync(process, Open, watchOver.Token) : Task.FromResult(false);

        EarlyExitResult outcome;
        var seen = false;
        try
        {
            outcome = await watch;
        }
        finally
        {
            // The caller releases the handle, so the polling has to be over first.
            watchOver.Cancel();
            seen = await look;
        }

        if (outcome.Kind == EarlyExitKind.StillRunning && (seen || !lookForWindow))
        {
            Open();
        }

        return outcome;
    }

    // True when the window was seen, whether or not the settle time was over before the watch ended.
    private async Task<bool> AwaitWindowAsync(IRunningProcess process, Action open, CancellationToken watchOver)
    {
        var seen = false;
        try
        {
            while (!process.HasWindow)
            {
                await _delay(WindowPollInterval, watchOver);
            }

            seen = true;
            await _delay(WindowSettleTime, watchOver);
            if (!process.HasExited)
            {
                open();
            }
        }
        catch (OperationCanceledException) when (watchOver.IsCancellationRequested)
        {
            // The watch ended first; its outcome decides.
        }

        return seen;
    }

    // Callers drop the task, so nothing the start or the watch throws may escape it.
    private async Task ReportAsync(
        Func<LaunchResult> start,
        Func<IRunningProcess, Task<EarlyExitResult>> watch,
        string? trackedProject)
    {
        if (StartOrReport(start) is not { } process)
        {
            return;
        }

        WatchStarted?.Invoke(process);
        try
        {
            if (await WatchToEndAsync(process, watch, trackedProject) is { } notice)
            {
                _notify(notice);
            }
        }
        finally
        {
            WatchEnded?.Invoke(process);
        }
    }

    // Null, with the failure reported, when nothing was started.
    private IRunningProcess? StartOrReport(Func<LaunchResult> start)
    {
        LaunchResult result;
        try
        {
            result = start();
        }
        catch (Exception exception) when (IsLaunchFailure(exception))
        {
            _notify(EarlyExitNotice.Failure(exception.Message));
            return null;
        }

        if (result.Process is null)
        {
            _notify(EarlyExitNotice.Failure(result.Error ?? "The process could not be started."));
        }

        return result.Process;
    }

    // Disposing releases the launcher's handle only; the process keeps running. A tracked editor's handle is
    // released by the tracker once the process exits.
    private async Task<LaunchNotice?> WatchToEndAsync(
        IRunningProcess process,
        Func<IRunningProcess, Task<EarlyExitResult>> watch,
        string? trackedProject)
    {
        var tracked = _editors is not null && trackedProject is not null;
        var watchEnded = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        if (tracked)
        {
            TrackAsync(process, trackedProject!, watchEnded.Task).Forget();
        }

        try
        {
            return EarlyExitNotice.From(await watch(process));
        }
        catch (Exception exception) when (IsLaunchFailure(exception))
        {
            return EarlyExitNotice.Failure(exception.Message);
        }
        finally
        {
            watchEnded.SetResult();
            if (!tracked)
            {
                process.Dispose();
            }
        }
    }

    // Never kills the process; a wait that fails counts as the editor being gone. The handle is kept until the
    // early-exit watch has finished with it.
    private async Task TrackAsync(IRunningProcess process, string projectPath, Task watchEnded)
    {
        try
        {
            _editors!.Started(projectPath);
            await process.WaitForExitAsync(CancellationToken.None);
        }
        catch (Exception exception) when (IsLaunchFailure(exception))
        {
            // The handle is unusable, so there is nothing left to wait on.
        }
        finally
        {
            await watchEnded;
            process.Dispose();
            _editors!.Stopped(projectPath);
        }
    }

    private static bool IsLaunchFailure(Exception exception) =>
        exception is InvalidOperationException or Win32Exception or ArgumentException
            or PlatformNotSupportedException or IOException or ProcessStartException;
}
