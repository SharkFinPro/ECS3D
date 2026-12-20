using System;
using System.Collections.Generic;
using System.IO;

namespace ECS3DLauncher.Services;

// What startup recovery did: whether it undid an interrupted update, and why it could not when it failed.
public sealed record UpdateRecovery(bool Recovered, string? Failure)
{
    public static UpdateRecovery None { get; } = new(false, null);
}

// What the launcher does about updates before its window exists, and how it reports one that just finished.
public static class UpdateStartup
{
    public static string UpdatedFrom => "--updated-from";
    public static string RolledBackFrom => "--rolled-back-from";

    // Undoes an interrupted update and tidies leftovers, but only in a folder that holds an installed package. An
    // interrupted swap has moved build.json out of the folder, so its journal counts as that evidence too.
    public static UpdateRecovery Recover(string installDirectory, ILauncherLog log)
    {
        try
        {
            var layout = new UpdateLayout(installDirectory, HostOsDetector.Current());
            if (!File.Exists(Path.Combine(installDirectory, InstalledBuild.FileName)) && !File.Exists(layout.JournalFile))
            {
                return UpdateRecovery.None;
            }

            return UpdateCoordinator.StartupRecover(new UpdateInstaller(layout, log), log);
        }
        catch (Exception ex)
        {
            log.Error($"Update recovery failed: {ex.Message}");
            return new UpdateRecovery(false, ex.Message);
        }
    }

    // The toast for a recovery that failed; null when it did not.
    public static string? FailureNotice(UpdateRecovery recovery) =>
        recovery.Failure is { } failure ? "The last update could not be finished: " + failure : null;

    // "Updated to nightly 2026-12-19 #26." when this launcher was started by an update or a rollback.
    public static string? Notice(IReadOnlyList<string> arguments, InstalledBuild? installed)
    {
        if (installed is null)
        {
            return null;
        }

        for (var i = 0; i < arguments.Count; i++)
        {
            if (arguments[i] == UpdatedFrom)
            {
                return $"Updated to {UpdateText.Build(installed.Tag)}.";
            }

            if (arguments[i] == RolledBackFrom)
            {
                return $"Rolled back to {UpdateText.Build(installed.Tag)}.";
            }
        }

        return null;
    }
}
