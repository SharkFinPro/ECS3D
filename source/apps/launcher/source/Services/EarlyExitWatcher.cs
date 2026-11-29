using System;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public sealed class EarlyExitWatcher
{
    private static readonly TimeSpan LaunchSlack = TimeSpan.FromSeconds(2);
    private static readonly TimeSpan DefaultWindow = TimeSpan.FromSeconds(10);

    private readonly UserDataDirectory _userData;
    private readonly TimeSpan _window;
    private readonly Func<DateTime> _utcNow;

    public EarlyExitWatcher(UserDataDirectory userData)
        : this(userData, DefaultWindow)
    {
    }

    public EarlyExitWatcher(UserDataDirectory userData, TimeSpan window)
        : this(userData, window, () => DateTime.UtcNow)
    {
    }

    public EarlyExitWatcher(UserDataDirectory userData, TimeSpan window, Func<DateTime> utcNow)
    {
        _userData = userData;
        _window = window;
        _utcNow = utcNow;
    }

    // An editor or client writes the log of its slot, so the newest one written since the launch is the one that
    // just exited; the hosted server's path is fixed. The slack covers a log created before the watch began.
    private string LogFor(EngineExecutable executable, DateTime started) =>
        executable == EngineExecutable.Server
            ? _userData.LogFile(executable)
            : _userData.LatestLogFile(executable, started - LaunchSlack);

    // A caller that kills the process itself must cancel the watch first, or the kill reads as an early exit.
    public async Task<EarlyExitResult> WatchAsync(
        IRunningProcess process,
        EngineExecutable executable,
        CancellationToken cancellationToken)
    {
        var started = _utcNow();
        using var windowEnd = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        windowEnd.CancelAfter(_window);

        int exitCode;
        try
        {
            exitCode = await process.WaitForExitAsync(windowEnd.Token);
        }
        catch (OperationCanceledException)
        {
            var kind = cancellationToken.IsCancellationRequested
                ? EarlyExitKind.Cancelled
                : EarlyExitKind.StillRunning;
            return new EarlyExitResult(kind, executable, null, null);
        }

        if (exitCode == 0)
        {
            return new EarlyExitResult(EarlyExitKind.ExitedCleanly, executable, 0, null);
        }

        return new EarlyExitResult(EarlyExitKind.ExitedEarly, executable, exitCode, LogFor(executable, started));
    }
}
