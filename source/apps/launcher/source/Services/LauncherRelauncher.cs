using System.Collections.Generic;
using System.IO;

namespace ECS3DLauncher.Services;

// Starts the launcher in the install folder, not tied to this one, so it outlives it.
public sealed class LauncherRelauncher
{
    private readonly IProcessRunner _runner;
    private readonly UpdateLayout _layout;

    public LauncherRelauncher(IProcessRunner runner, UpdateLayout layout)
    {
        _runner = runner;
        _layout = layout;
    }

    // Throws ProcessStartException when the process cannot be started.
    public void Start(IReadOnlyList<string> arguments)
    {
        var file = Path.Combine(_layout.InstallDirectory, _layout.LauncherFileName);
        _runner.Start(new ProcessLaunch(file, arguments, _layout.InstallDirectory, HideWindow: false, EndWithLauncher: false, ControlInput: false))
            .Dispose();
    }
}
