using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public sealed class SystemProcessRunner : IProcessRunner
{
    // Held for the life of the launcher: the OS closes the handle when the launcher dies, which kills the members.
    private static readonly Lazy<KillOnCloseJob> LauncherJob = new(() => new KillOnCloseJob());

    public IRunningProcess Start(ProcessLaunch launch)
    {
        var startInfo = new ProcessStartInfo(launch.FileName)
        {
            WorkingDirectory = launch.WorkingDirectory,
            UseShellExecute = false,
            CreateNoWindow = launch.HideWindow,
            RedirectStandardInput = launch.ControlInput,
        };

        if (launch.ControlInput)
        {
            // Without a byte order mark, which would become part of the token line.
            startInfo.StandardInputEncoding = new UTF8Encoding(false);
        }

        foreach (var argument in launch.Arguments)
        {
            startInfo.ArgumentList.Add(argument);
        }

        try
        {
            var process = Process.Start(startInfo)
                ?? throw new ProcessStartException($"{launch.FileName} could not be started.");
            if (launch.EndWithLauncher)
            {
                TieToLauncher(process);
            }

            if (launch.ControlInput)
            {
                SendEmptyToken(process);
            }

            return new SystemRunningProcess(process, launch.ControlInput);
        }
        catch (Exception exception) when (exception is Win32Exception or InvalidOperationException)
        {
            throw new ProcessStartException($"{launch.FileName} could not be started: {exception.Message}", exception);
        }
    }

    // The first line is the edit token, which a hosted play server does not use. The pipe then stays open.
    private static void SendEmptyToken(Process process)
    {
        try
        {
            process.StandardInput.Write('\n');
            process.StandardInput.Flush();
        }
        catch (IOException)
        {
            // The process exited already; whoever waits on it reports that.
        }
    }

    // Best effort: a process that cannot be tied still runs, and the launcher's own Stop paths still end it.
    private static void TieToLauncher(Process process)
    {
        if (!OperatingSystem.IsWindows())
        {
            return;
        }

        try
        {
            LauncherJob.Value.Assign(process);
        }
        catch (Win32Exception)
        {
            // The process exited first, or the OS refused the job; it simply is not tied.
        }
    }

    private sealed class SystemRunningProcess : IRunningProcess
    {
        private readonly Process _process;

        private readonly bool _controlInput;

        public SystemRunningProcess(Process process, bool controlInput)
        {
            _process = process;
            _controlInput = controlInput;
        }

        private int? _finalExitCode;
        private bool _disposed;

        public bool HasExited => _disposed || _process.HasExited;

        public int? ExitCode
        {
            get
            {
                if (_disposed)
                {
                    return _finalExitCode;
                }

                return _process.HasExited ? _process.ExitCode : null;
            }
        }

        public bool CanDetectWindow => OperatingSystem.IsWindows();

        public bool HasWindow
        {
            get
            {
                if (_disposed || !CanDetectWindow)
                {
                    return false;
                }

                try
                {
                    // The handle is cached from the first look, which may have been before the window existed.
                    _process.Refresh();
                    return !_process.HasExited && _process.MainWindowHandle != IntPtr.Zero;
                }
                catch (Exception exception)
                    when (exception is InvalidOperationException or Win32Exception or NotSupportedException)
                {
                    return false;
                }
            }
        }

        public async Task<int> WaitForExitAsync(CancellationToken cancellationToken)
        {
            await _process.WaitForExitAsync(cancellationToken).ConfigureAwait(false);
            return ExitCode ?? -1;
        }

        public void CloseInput()
        {
            if (_disposed)
            {
                return;
            }

            try
            {
                _process.StandardInput.Close();
            }
            catch (Exception exception) when (exception is InvalidOperationException or IOException)
            {
                // No redirected input, or the process is gone; the stop's wait and kill still apply.
            }
        }

        public void Kill()
        {
            if (_disposed)
            {
                return;
            }

            try
            {
                _process.Kill(true);
            }
            catch (Exception exception)
                when (exception is InvalidOperationException or Win32Exception or AggregateException)
            {
                // The process exited first, or part of its tree already had; either way it is gone.
            }
        }

        public void Dispose()
        {
            if (_disposed)
            {
                return;
            }

            if (_process.HasExited)
            {
                _finalExitCode = _process.ExitCode;
            }

            // Process.Dispose leaves a redirected input open once it has been used.
            if (_controlInput)
            {
                CloseInput();
            }

            _disposed = true;
            _process.Dispose();
        }
    }
}
