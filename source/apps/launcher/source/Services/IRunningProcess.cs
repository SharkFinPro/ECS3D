using System;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public interface IRunningProcess : IDisposable
{
    bool HasExited { get; }

    int? ExitCode { get; }

    // False where the platform cannot say whether a process has a window.
    bool CanDetectWindow { get; }

    // False once the process has exited or its handle was released. Never throws.
    bool HasWindow { get; }

    Task<int> WaitForExitAsync(CancellationToken cancellationToken);

    // Ends the redirected standard input, which asks a --control-stdin server to shut down.
    void CloseInput();

    void Kill();
}
