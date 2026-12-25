using System;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public static class ProcessStop
{
    // A kill returns before the process is gone, so it gets this long to leave.
    public static readonly TimeSpan KillWait = TimeSpan.FromSeconds(2);

    public static Task StopAsync(this IRunningProcess process, TimeSpan grace) =>
        process.StopAsync(grace, TimeProvider.System);

    // Asks the process to shut down by closing its input, and kills it if it is still running after the grace.
    // Nothing here resumes on the caller's context, so the UI thread may block on the task.
    public static async Task StopAsync(this IRunningProcess process, TimeSpan grace, TimeProvider clock)
    {
        process.CloseInput();
        if (await ExitsWithinAsync(process, grace, clock).ConfigureAwait(false))
        {
            return;
        }

        process.Kill();
        await ExitsWithinAsync(process, KillWait, clock).ConfigureAwait(false);
    }

    private static async Task<bool> ExitsWithinAsync(IRunningProcess process, TimeSpan wait, TimeProvider clock)
    {
        using var deadline = new CancellationTokenSource(wait, clock);
        try
        {
            await process.WaitForExitAsync(deadline.Token).ConfigureAwait(false);
            return true;
        }
        catch (OperationCanceledException)
        {
            return false;
        }
    }
}
