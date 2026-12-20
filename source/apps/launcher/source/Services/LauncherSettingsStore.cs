using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace ECS3DLauncher.Services;

public sealed class LauncherSettingsStore
{
    private const int SchemaVersion = 1;
    private const string ProjectsFolderName = "ECS3D Projects";

    private static readonly JsonSerializerOptions Pretty = new() { WriteIndented = true };

    private readonly IFileSystem _fileSystem;
    private readonly ILauncherLog _log;
    private readonly string _path;
    private readonly Func<string> _documents;
    private JsonObject _root = new();

    public LauncherSettingsStore(IFileSystem fileSystem, ILauncherLog log, UserDataDirectory userData)
        : this(fileSystem, log, userData, () => DocumentsFolder(HostOsDetector.Current(), Environment.GetFolderPath))
    {
    }

    public LauncherSettingsStore(
        IFileSystem fileSystem,
        ILauncherLog log,
        UserDataDirectory userData,
        Func<string> documents)
    {
        _fileSystem = fileSystem;
        _log = log;
        _path = userData.SettingsFile();
        _documents = documents;
    }

    public string FilePath => _path;

    // .NET maps MyDocuments to the home folder on Linux and macOS; the engine uses <home>/Documents there.
    public static string DocumentsFolder(HostOs os, Func<Environment.SpecialFolder, string> getFolder) =>
        os == HostOs.Windows
            ? getFolder(Environment.SpecialFolder.MyDocuments)
            : Path.Combine(getFolder(Environment.SpecialFolder.UserProfile), "Documents");

    public LauncherSettings Defaults() =>
        new() { ProjectsDirectory = Path.Combine(_documents(), ProjectsFolderName) };

    public LauncherSettings Load()
    {
        _root = new JsonObject();
        if (!_fileSystem.FileExists(_path))
        {
            return Defaults();
        }

        var root = ReadRoot();
        if (root is null)
        {
            return Defaults();
        }

        try
        {
            var settings = Parse(new SettingsFieldReader(root, _path, _log));
            _root = root;
            return settings;
        }
        catch (ArgumentException ex)
        {
            // A hand-edited file with a repeated key can surface here, when a field is first read.
            _log.Warn($"{_path}: could not read settings: {ex.Message}; using defaults");
            return Defaults();
        }
    }

    public bool Save(LauncherSettings settings)
    {
        try
        {
            Apply(settings);
            var directory = Path.GetDirectoryName(_path);
            if (!string.IsNullOrEmpty(directory))
            {
                _fileSystem.CreateDirectory(directory);
            }

            _fileSystem.WriteAllTextAtomic(_path, _root.ToJsonString(Pretty));
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _log.Warn($"{_path}: could not save settings: {ex.Message}");
            return false;
        }
    }

    private JsonObject? ReadRoot()
    {
        try
        {
            var node = JsonNode.Parse(_fileSystem.ReadAllText(_path));
            if (node is JsonObject root)
            {
                return root;
            }

            _log.Warn($"{_path}: the top level is not an object; using defaults");
        }
        catch (Exception ex) when (ex is JsonException or IOException or UnauthorizedAccessException or ArgumentException)
        {
            _log.Warn($"{_path}: could not read settings: {ex.Message}; using defaults");
        }

        return null;
    }

    private LauncherSettings Parse(SettingsFieldReader reader)
    {
        var defaults = Defaults();
        var updates = reader.ReadUpdates(
            "updates", new UpdateSettings(defaults.UpdateChannel, defaults.CheckForUpdates, defaults.SkippedUpdate, false));
        return new LauncherSettings
        {
            EngineDirectory = reader.ReadNullableString("engineDirectory", defaults.EngineDirectory),
            ProjectsDirectory = reader.ReadFolder("projectsDirectory", defaults.ProjectsDirectory),
            EditorConsole = reader.ReadBool("editorConsole", defaults.EditorConsole),
            ServerConsole = reader.ReadBool("serverConsole", defaults.ServerConsole),
            CloseAfterOpen = reader.ReadBool("closeAfterOpen", defaults.CloseAfterOpen),
            HostPort = reader.ReadPort("hostPort", defaults.HostPort),
            LastJoin = reader.ReadLastJoin("lastJoin"),
            ProjectsView = reader.ReadChoice(
                "projectsView", defaults.ProjectsView, LauncherSettings.GridView, LauncherSettings.ListView),
            UpdateChannel = updates.Channel,
            KeepChannelAsRead = updates.KeepChannelAsRead,
            CheckForUpdates = updates.CheckAutomatically,
            SkippedUpdate = updates.SkippedTag,
        };
    }

    private void Apply(LauncherSettings settings)
    {
        // A file a newer launcher wrote keeps its version, so this one does not claim to have downgraded it.
        var existing = _root["version"] is JsonValue value && value.TryGetValue<int>(out var number) ? number : 0;
        _root["version"] = Math.Max(SchemaVersion, existing);
        _root["engineDirectory"] = settings.EngineDirectory;
        _root["projectsDirectory"] = settings.ProjectsDirectory;
        _root["editorConsole"] = settings.EditorConsole;
        _root["serverConsole"] = settings.ServerConsole;
        _root["closeAfterOpen"] = settings.CloseAfterOpen;
        _root["hostPort"] = settings.HostPort;
        _root["projectsView"] = settings.ProjectsView;
        ApplyLastJoin(settings.LastJoin);
        ApplyUpdates(settings);
    }

    private void ApplyUpdates(LauncherSettings settings)
    {
        if (_root["updates"] is not JsonObject updates)
        {
            updates = new JsonObject();
            _root["updates"] = updates;
        }

        if (!settings.KeepChannelAsRead)
        {
            updates["channel"] = UpdateChannels.Key(settings.UpdateChannel);
        }

        updates["checkAutomatically"] = settings.CheckForUpdates;
        if (settings.SkippedUpdate is null)
        {
            updates.Remove("skippedTag");
        }
        else
        {
            updates["skippedTag"] = settings.SkippedUpdate;
        }
    }

    // Edits the existing object in place so fields this version does not know survive.
    private void ApplyLastJoin(LastJoin? join)
    {
        if (join is null)
        {
            _root.Remove("lastJoin");
            return;
        }

        if (_root["lastJoin"] is JsonObject existing)
        {
            existing["address"] = join.Address;
            existing["port"] = join.Port;
            return;
        }

        _root["lastJoin"] = new JsonObject { ["address"] = join.Address, ["port"] = join.Port };
    }
}
