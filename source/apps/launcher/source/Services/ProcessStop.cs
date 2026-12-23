using System;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public static class ProcessStop
{
    // Asks the process to shut down by closing its input, and kills it if it is still running after the grace.
    // Nothing here resumes on the caller's context, so the UI thread may block on the task.
    public static async Task StopAsync(this IRunningProcess process, TimeSpan grace)
    {
        process.CloseInput();
        using var deadline = new CancellationTokenSource(grace);
        try
        {
            await process.WaitForExitAsync(deadline.Token).ConfigureAwait(false);
        }
        catch (OperationCanceledException)
        {
            process.Kill();
        }
    }
}
