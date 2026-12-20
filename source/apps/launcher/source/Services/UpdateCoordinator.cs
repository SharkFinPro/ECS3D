using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public enum UpdateApplyStatus
{
    Restarting,
    Blocked,
    Failed,
    Cancelled,
    InstalledNotRestarted,
}

public sealed record UpdateApplyResult(UpdateApplyStatus Status, EngineProcessCounts? Running, string? Error)
{
    public static UpdateApplyResult Restarting { get; } = new(UpdateApplyStatus.Restarting, null, null);

    public static UpdateApplyResult Cancelled { get; } = new(UpdateApplyStatus.Cancelled, null, null);

    public static UpdateApplyResult Block(EngineProcessCounts running) => new(UpdateApplyStatus.Blocked, running, null);

    public static UpdateApplyResult Fail(string error) => new(UpdateApplyStatus.Failed, null, error);

    public static UpdateApplyResult NotRestarted(string error) => new(UpdateApplyStatus.InstalledNotRestarted, null, error);
}

public sealed record UpdateCoordinatorServices
{
    // Null for a development build, which never updates.
    public InstalledBuild? Installed { get; init; }

    public required UpdateLayout Layout { get; init; }

    public required UpdateChecker Checker { get; init; }

    public required IUpdateHttp Http { get; init; }

    public required PackageDownloader Downloader { get; init; }

    public required UpdateInstaller Installer { get; init; }

    public required IProcessList Processes { get; init; }

    public required IFileSystem Files { get; init; }

    public required HostOs Os { get; init; }

    // The package platform id this computer downloads; null when no package exists for it.
    public string? Platform { get; init; }

    public required ILauncherLog Log { get; init; }

    public required Func<LauncherSettings> Settings { get; init; }

    public required Func<string?, SettingsUpdate> SaveSkipped { get; init; }

    // Starts the launcher in the install folder with these arguments and asks the app to exit.
    public required Action<IReadOnlyList<string>> Relaunch { get; init; }

    // Stands in for the package extractor; tests act in the middle of an extraction through it.
    internal Func<string, string, CancellationToken, string>? Extract { get; init; }
}

// The one place the self-update flow lives: check, guard against running apps, download, verify, swap, restart.
public sealed class UpdateCoordinator
{
    private readonly UpdateCoordinatorServices _services;

    public UpdateCoordinator(UpdateCoordinatorServices services)
    {
        _services = services;
    }

    public InstalledBuild? Installed => _services.Installed;

    public bool CanRollBack => Installed is not null && _services.Installer.HasPrevious;

    // Null when no earlier version is kept or its build.json is unreadable.
    public InstalledBuild? PreviousBuild =>
        CanRollBack && _services.Installer.PreviousPackageDirectory is { } directory
            ? InstalledBuild.Read(_services.Files, _services.Log, directory)
            : null;

    public static UpdateRecovery StartupRecover(UpdateInstaller installer, ILauncherLog log)
    {
        var recovered = false;
        try
        {
            recovered = installer.Recover();
            installer.CleanUp();
        }
        catch (Exception ex)
        {
            log.Error($"Update recovery failed: {ex.Message}");
            return new UpdateRecovery(recovered, ex.Message);
        }

        return new UpdateRecovery(recovered, null);
    }

    public Task<UpdateCheckResult> CheckAsync(CancellationToken cancellationToken)
    {
        var settings = _services.Settings();
        return _services.Checker.CheckAsync(Installed, settings.UpdateChannel, settings.SkippedUpdate, cancellationToken);
    }

    public EngineProcessCounts RunningEngineApps() =>
        EngineProcessCounts.Count(
            EngineProcessScan.RunningFrom(_services.Processes, _services.Layout.InstallDirectory, _services.Os));

    public SettingsUpdate Skip(UpdateOffer offer) => _services.SaveSkipped(offer.Tag);

    public async Task<UpdateApplyResult> UpdateAsync(UpdateOffer offer, IProgress<DownloadProgress>? progress,
        CancellationToken cancellationToken)
    {
        var installed = Installed;
        if (installed is null)
        {
            return UpdateApplyResult.Fail("Updates are available only in a downloaded package.");
        }

        UpdateApplyResult? ended;
        try
        {
            ended = await InstallOfferAsync(offer, progress, cancellationToken);
        }
        catch (OperationCanceledException)
        {
            CleanUp();
            return UpdateApplyResult.Cancelled;
        }
        catch (Exception ex)
        {
            return Fail(ex);
        }

        return ended ?? Restart([UpdateStartup.UpdatedFrom, installed.Tag]);
    }

    public UpdateApplyResult RollBack()
    {
        if (Installed is not { } cached || !_services.Installer.HasPrevious)
        {
            return UpdateApplyResult.Fail("There is no earlier version to go back to.");
        }

        if (BlockedResult() is { } blocked)
        {
            return blocked;
        }

        // An update whose restart failed has already replaced the files this launcher was started from.
        var installed = InstalledBuild.Read(_services.Files, _services.Log, _services.Layout.InstallDirectory) ?? cached;
        try
        {
            _services.Installer.RollBack();
        }
        catch (Exception ex)
        {
            return Fail(ex);
        }

        if (_services.SaveSkipped(installed.Tag).SaveFailed)
        {
            _services.Log.Warn("The rolled-back build could not be remembered as skipped, so it may be offered again.");
        }

        return Restart([UpdateStartup.RolledBackFrom, installed.Tag]);
    }

    private async Task<UpdateApplyResult?> InstallOfferAsync(UpdateOffer offer, IProgress<DownloadProgress>? progress,
        CancellationToken cancellationToken)
    {
        if (await Task.Run(BlockedResult, cancellationToken) is { } blocked)
        {
            return blocked;
        }

        var root = await DownloadAndExtract(offer, progress, cancellationToken);
        return await Task.Run(() => InstallExtracted(root, offer), cancellationToken);
    }

    private async Task<string> DownloadAndExtract(UpdateOffer offer, IProgress<DownloadProgress>? progress,
        CancellationToken cancellationToken)
    {
        var package = offer.Package;
        var archive = Path.Combine(_services.Layout.DownloadDirectory, Path.GetFileName(package.File));
        await _services.Downloader.DownloadAsync(
            token => _services.Http.OpenReadAsync(package.Url, token),
            archive,
            package.Size,
            package.Sha256,
            progress,
            cancellationToken);
        var extract = _services.Extract ?? PackageExtractor.ExtractToStaging;
        return await Task.Run(
            () => extract(archive, _services.Layout.StagingDirectory, cancellationToken),
            cancellationToken);
    }

    // Returns the result that ends the update early, or null once the package is installed.
    private UpdateApplyResult? InstallExtracted(string root, UpdateOffer offer)
    {
        var built = InstalledBuild.Read(_services.Files, _services.Log, root);
        if (built is null || built.Tag != offer.Tag || built.Platform != _services.Platform)
        {
            CleanUp();
            return UpdateApplyResult.Fail("The downloaded package is not the build that was offered, so it was not installed.");
        }

        if (BlockedResult() is { } blocked)
        {
            CleanUp();
            return blocked;
        }

        _services.Installer.Install(root);
        CleanUp();
        return null;
    }

    private UpdateApplyResult? BlockedResult()
    {
        var running = RunningEngineApps();
        return running.Total > 0 ? UpdateApplyResult.Block(running) : null;
    }

    private UpdateApplyResult Restart(IReadOnlyList<string> arguments)
    {
        try
        {
            _services.Relaunch(arguments);
        }
        catch (Exception ex)
        {
            _services.Log.Error($"The launcher could not restart: {ex.Message}");
            return UpdateApplyResult.NotRestarted("The change was installed, but the launcher could not restart: " + ex.Message);
        }

        return UpdateApplyResult.Restarting;
    }

    private UpdateApplyResult Fail(Exception ex)
    {
        _services.Log.Error($"Update failed: {ex.Message}");
        CleanUp();
        return UpdateApplyResult.Fail(ex.Message);
    }

    private void CleanUp() => _services.Installer.CleanUp();
}
