using System.IO;

namespace ECS3DLauncher.Services;

// Every folder lives under one root inside the install folder, so each move stays on one volume.
public sealed class UpdateLayout
{
    public static string FolderName => ".update";

    public UpdateLayout(string installDirectory, HostOs os)
    {
        InstallDirectory = Path.TrimEndingDirectorySeparator(Path.GetFullPath(installDirectory));
        Os = os;
        UpdateRoot = Path.Combine(InstallDirectory, FolderName);
        DownloadDirectory = Path.Combine(UpdateRoot, "download");
        StagingDirectory = Path.Combine(UpdateRoot, "staging");
        PreviousDirectory = Path.Combine(UpdateRoot, "previous");
        JournalFile = Path.Combine(UpdateRoot, "swap.json");
        LauncherFileName = os == HostOs.Windows ? "ECS3DLauncher.exe" : "ECS3DLauncher";
    }

    public string InstallDirectory { get; }

    public string UpdateRoot { get; }

    public string DownloadDirectory { get; }

    public string StagingDirectory { get; }

    public string PreviousDirectory { get; }

    public string JournalFile { get; }

    public string LauncherFileName { get; }

    internal HostOs Os { get; }
}