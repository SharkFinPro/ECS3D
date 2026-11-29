using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;

namespace ECS3DLauncher.Services;

// Mirrors userDataDirectory() in the engine's source/libs/log/UserDataDirectory.cpp.
public sealed class UserDataDirectory
{
    private const string AppFolder = "ECS3D";
    private const int MaxLogSlots = 16;

    private readonly HostOs _os;
    private readonly Func<string, string?> _getEnvironmentVariable;

    public UserDataDirectory()
        : this(HostOsDetector.Current(), Environment.GetEnvironmentVariable)
    {
    }

    public UserDataDirectory(HostOs os, Func<string, string?> getEnvironmentVariable)
    {
        _os = os;
        _getEnvironmentVariable = getEnvironmentVariable;
    }

    public string Resolve()
    {
        switch (_os)
        {
            case HostOs.Windows:
                return Under("APPDATA") ?? AppFolder;
            case HostOs.MacOs:
                return Under("HOME", "Library", "Application Support") ?? AppFolder;
            default:
                return Under("XDG_CONFIG_HOME") ?? Under("HOME", ".config") ?? AppFolder;
        }
    }

    public string LogFile(EngineExecutable executable) =>
        Path.Combine(Resolve(), "logs", EngineExecutableNames.LogName(executable) + ".log");

    // The log an editor or client most recently wrote: each running instance writes <app>.log or <app>-<k>.log
    // (slots 2 to 16, see LogSlot in the engine's log library). Falls back to the plain name when none exists.
    // Only files written at or after notBefore count, so an instance that died before creating its log does not
    // name another running instance's.
    public string LatestLogFile(EngineExecutable executable, DateTime notBefore)
    {
        var logs = Path.Combine(Resolve(), "logs");
        var stem = EngineExecutableNames.LogName(executable);
        var latest = LogFile(executable);
        var latestTime = notBefore;

        for (var slot = 1; slot <= MaxLogSlots; slot++)
        {
            var file = Path.Combine(logs, slot == 1 ? stem + ".log" : stem + "-" + slot.ToString(CultureInfo.InvariantCulture) + ".log");
            if (!File.Exists(file))
            {
                continue;
            }

            var written = File.GetLastWriteTimeUtc(file);
            if (written >= latestTime)
            {
                latest = file;
                latestTime = written;
            }
        }

        return latest;
    }

    public string LauncherLogFile() => Path.Combine(Resolve(), "logs", "launcher.log");

    public string SettingsFile() => Path.Combine(Resolve(), "launcher-settings.json");

    public string RecentProjectsFile() => Path.Combine(Resolve(), "recent-projects.json");

    // An empty variable is as useless as an unset one.
    private string? Under(string variable, params string[] subfolders)
    {
        var value = _getEnvironmentVariable(variable);
        if (string.IsNullOrEmpty(value))
        {
            return null;
        }

        var parts = new List<string> { value };
        parts.AddRange(subfolders);
        parts.Add(AppFolder);
        return Path.Combine(parts.ToArray());
    }
}
