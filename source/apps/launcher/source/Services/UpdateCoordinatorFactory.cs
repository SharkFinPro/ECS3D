using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public static class UpdateCoordinatorFactory
{
    // The coordinator the running launcher uses: its own folder is the install folder.
    public static UpdateCoordinator Create(string installDirectory, SettingsEditor settings, ILauncherLog log,
        LauncherRestart restart)
    {
        var files = new PhysicalFileSystem();
        var layout = new UpdateLayout(installDirectory, HostOsDetector.Current());
        var http = new HttpUpdateClient();
        return new UpdateCoordinator(new UpdateCoordinatorServices
        {
            Installed = InstalledBuild.Read(files, log, layout.InstallDirectory),
            Layout = layout,
            Checker = new UpdateChecker(channel => UpdateFeeds.For(channel, http), PackagePlatform.Current()),
            Http = http,
            Downloader = new PackageDownloader(),
            Installer = new UpdateInstaller(layout, log),
            Processes = new SystemProcessList(),
            Files = files,
            Os = layout.Os,
            Platform = PackagePlatform.Current(),
            Log = log,
            Settings = () => settings.Current,
            SaveSkipped = settings.SetSkippedUpdate,
            Relaunch = restart.Request,
        });
    }

    // A coordinator for a launcher that is not an installed package: it never checks or installs.
    public static UpdateCoordinator Inert()
    {
        var log = new SilentLog();
        var layout = new UpdateLayout(AppContext.BaseDirectory, HostOsDetector.Current());
        return new UpdateCoordinator(new UpdateCoordinatorServices
        {
            Installed = null,
            Layout = layout,
            Checker = new UpdateChecker(_ => null, null),
            Http = new UnavailableUpdateHttp(),
            Downloader = new PackageDownloader(),
            Installer = new UpdateInstaller(layout, log),
            Processes = new SystemProcessList(),
            Files = new PhysicalFileSystem(),
            Os = layout.Os,
            Platform = null,
            Log = log,
            Settings = () => new LauncherSettings(),
            SaveSkipped = _ => SettingsUpdate.None,
            Relaunch = _ => { },
        });
    }
}

internal sealed class UnavailableUpdateHttp : IUpdateHttp
{
    public Task<string> GetStringAsync(Uri uri, CancellationToken cancellationToken) =>
        throw new UpdateFeedException("Updates are not available.");

    public Task<Stream> OpenReadAsync(Uri uri, CancellationToken cancellationToken) =>
        throw new UpdateFeedException("Updates are not available.");
}

internal sealed class SilentLog : ILauncherLog
{
    public void Warn(string message)
    {
        // The inert coordinator has nothing worth logging.
    }

    public void Error(string message)
    {
        // The inert coordinator has nothing worth logging.
    }
}
