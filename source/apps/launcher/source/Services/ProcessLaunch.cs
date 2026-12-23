using System.Collections.Generic;

namespace ECS3DLauncher.Services;

public sealed record ProcessLaunch(
    string FileName,
    IReadOnlyList<string> Arguments,
    string WorkingDirectory,
    bool HideWindow,
    bool EndWithLauncher,
    // Redirects standard input and sends the empty token line of the server's --control-stdin.
    bool ControlInput);
