namespace ECS3DLauncher.Services;

public sealed record LastJoin(string Address, int Port);

public sealed record LauncherSettings
{
    public static string GridView => "grid";
    public static string ListView => "list";

    // Null or empty means the launcher's own folder.
    public string? EngineDirectory { get; init; }

    public string ProjectsDirectory { get; init; } = "";

    public bool EditorConsole { get; init; }

    public bool ServerConsole { get; init; }

    public bool CloseAfterOpen { get; init; }

    public int HostPort { get; init; } = EnginePorts.Default;

    public LastJoin? LastJoin { get; init; }

    public string ProjectsView { get; init; } = GridView;

    public UpdateChannel UpdateChannel { get; init; } = UpdateChannel.Nightly;

    // The file named a channel this launcher does not know or cannot offer; it is written back as read until the
    // user picks one.
    public bool KeepChannelAsRead { get; init; }

    public bool CheckForUpdates { get; init; } = true;

    // The tag of the build the user chose not to be offered; null when none.
    public string? SkippedUpdate { get; init; }

    public LaunchOptions ToLaunchOptions() => new(EditorConsole, ServerConsole);
}
