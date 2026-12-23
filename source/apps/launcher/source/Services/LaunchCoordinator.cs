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

    // Raised once per editor that comes up: when its window appears, or, where that cannot be told, when it is
    // still running as the watch window ends. May be raised on any thread.
    public event Action? EditorOpened;

    // The returned task ends when the watch window does; callers that do not care may drop it.
    public Task OpenProjectAsync(string projectFolder, LaunchOptions options) =>
        ReportAsync(
            () => _launcher.OpenProject(projectFolder, options),
            process => WatchEditorAsync(process, options),
            projectFolder);

    public Task ExploreEngineAsync(LaunchOptions options) =>
        ReportAsync(() => _launcher.ExploreEngine(options), process => WatchEditorAsync(process, options), null);

    public Task PlayProjectAsync(string projectFolder) =>
        ReportAsync(() => _launcher.PlayProject(projectFolder), WatchClientAsync, null);

    public Task JoinGameAsync(string address, int port) =>
        ReportAsync(() => _launcher.JoinGame(address, port), WatchClientAsync, null);

    private Task<EarlyExitResult> WatchClientAsync(IRunningProcess process) =>
        _watcher.WatchAsync(process, EngineExecutable.Client, CancellationToken.None);

    private async Task<EarlyExitResult> WatchEditorAsync(IRunningProcess process, LaunchOptions options)
    {
        // The editor's console window belongs to its process and would pass for the editor's own window.
        var lookForWindow = process.CanDetectWindow && !options.EditorConsole;
        using var watchOver = new CancellationTokenSource();
        var watch = _watcher.WatchAsync(process, EngineExecutable.Editor, CancellationToken.None);
        var look = lookForWindow ? AwaitWindowAsync(process, watchOver.Token) : Task.CompletedTask;

        EarlyExitResult outcome;
        try
        {
            outcome = await watch;
        }
        finally
        {
            // The caller releases the handle, so the polling has to be over first.
            watchOver.Cancel();
            await look;
        }

        if (!lookForWindow && outcome.Kind == EarlyExitKind.StillRunning)
        {
            EditorOpened?.Invoke();
        }

        return outcome;
    }

    private async Task AwaitWindowAsync(IRunningProcess process, CancellationToken watchOver)
    {
        try
        {
            while (!watchOver.IsCancellationRequested)
            {
                if (process.HasWindow)
                {
                    EditorOpened?.Invoke();
                    return;
                }

                await _delay(WindowPollInterval, watchOver);
            }
        }
        catch (OperationCanceledException) when (watchOver.IsCancellationRequested)
        {
            // The watch ended first, so no window is coming that this launch can report.
        }
    }

    // Callers drop the task, so nothing the start or the watch throws may escape it.
    private async Task ReportAsync(
        Func<LaunchResult> start,
        Func<IRunningProcess, Task<EarlyExitResult>> watch,
        string? trackedProject)
    {
        LaunchResult result;
        try
        {
            result = start();
        }
        catch (Exception exception) when (IsLaunchFailure(exception))
        {
            _notify(EarlyExitNotice.Failure(exception.Message));
            return;
        }

        if (result.Process is null)
        {
            _notify(EarlyExitNotice.Failure(result.Error ?? "The process could not be started."));
            return;
        }

        // Disposing releases the launcher's handle only; the process keeps running. A tracked editor's
        // handle is released by the tracker once the process exits.
        var process = result.Process;
        var tracked = _editors is not null && trackedProject is not null;
        var watchEnded = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        if (tracked)
        {
            TrackAsync(process, trackedProject!, watchEnded.Task).Forget();
        }

        LaunchNotice? notice;
        try
        {
            var outcome = await watch(process);
            notice = EarlyExitNotice.From(outcome);
        }
        catch (Exception exception) when (IsLaunchFailure(exception))
        {
            notice = EarlyExitNotice.Failure(exception.Message);
        }
        finally
        {
            watchEnded.SetResult();
            if (!tracked)
            {
                process.Dispose();
            }
        }

        if (notice is not null)
        {
            _notify(notice);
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
