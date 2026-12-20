using System;
using System.Collections.Generic;

namespace ECS3DLauncher.Services;

// Starts the launcher again from the install folder and then asks the app to exit. The app sets Exit once its
// lifetime exists.
public sealed class LauncherRestart
{
    private readonly Action<IReadOnlyList<string>> _start;

    public LauncherRestart(Action<IReadOnlyList<string>> start)
    {
        _start = start;
    }

    public Action? Exit { get; set; }

    // Throws when the new launcher cannot be started; the old one then keeps running.
    public void Request(IReadOnlyList<string> arguments)
    {
        _start(arguments);
        Exit?.Invoke();
    }
}
