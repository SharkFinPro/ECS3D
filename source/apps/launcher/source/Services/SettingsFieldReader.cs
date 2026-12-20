using System;
using System.Text.Json.Nodes;

namespace ECS3DLauncher.Services;

internal readonly record struct UpdateSettings(
    UpdateChannel Channel, bool CheckAutomatically, string? SkippedTag, bool KeepChannelAsRead);

// Reads one field at a time so a bad value costs only that field, with a log line naming it.
internal sealed class SettingsFieldReader
{
    private readonly JsonObject _root;
    private readonly string _file;
    private readonly ILauncherLog _log;
    private readonly string _prefix;

    public SettingsFieldReader(JsonObject root, string file, ILauncherLog log)
        : this(root, file, log, "")
    {
    }

    private SettingsFieldReader(JsonObject root, string file, ILauncherLog log, string prefix)
    {
        _root = root;
        _file = file;
        _log = log;
        _prefix = prefix;
    }

    public string? ReadNullableString(string name, string? fallback)
    {
        if (_root.TryGetPropertyValue(name, out var node) && node is null)
        {
            return null;
        }

        return Read(name, fallback, _ => true, "a string");
    }

    public string ReadString(string name, string fallback) =>
        Read(name, fallback, _ => true, "a string");

    public string ReadFolder(string name, string fallback) =>
        Read(name, fallback, value => !string.IsNullOrWhiteSpace(value), "a folder path");

    public bool ReadBool(string name, bool fallback) => Read(name, fallback, _ => true, "true or false");

    public int ReadPort(string name, int fallback) =>
        Read(name, fallback, SettingsInput.IsPort, "a whole number from 1 to 65535");

    public string ReadChoice(string name, string fallback, params string[] allowed) =>
        Read(name, fallback, value => Array.IndexOf(allowed, value) >= 0, "one of " + string.Join(", ", allowed));

    public LastJoin? ReadLastJoin(string name)
    {
        if (!_root.TryGetPropertyValue(name, out var node) || node is null)
        {
            return null;
        }

        if (node is JsonObject join)
        {
            var reader = new SettingsFieldReader(join, _file, _log);
            var address = reader.ReadString("address", "");
            var port = reader.ReadPort("port", 0);
            if (address.Length > 0 && port != 0)
            {
                return new LastJoin(address, port);
            }
        }

        Warn(name, "an object with an address and a port");
        return null;
    }

    public UpdateSettings ReadUpdates(string name, UpdateSettings fallback)
    {
        if (!_root.TryGetPropertyValue(name, out var node))
        {
            return fallback;
        }

        if (node is not JsonObject updates)
        {
            Warn(name, "an object with a channel, checkAutomatically and skippedTag");
            return fallback;
        }

        var reader = new SettingsFieldReader(updates, _file, _log, name + ".");
        var key = reader.Read("channel", UpdateChannels.Key(fallback.Channel), IsAvailableChannel, "an available channel (nightly)");
        UpdateChannels.TryParse(key, out var channel);
        return new UpdateSettings(
            channel,
            reader.ReadBool("checkAutomatically", fallback.CheckAutomatically),
            NullIfEmpty(reader.ReadNullableString("skippedTag", fallback.SkippedTag)),
            HoldsUnusableChannel(updates));
    }

    private static bool HoldsUnusableChannel(JsonObject updates) =>
        updates.TryGetPropertyValue("channel", out var node)
        && !(node is JsonValue value && value.TryGetValue<string>(out var key) && IsAvailableChannel(key));

    private static bool IsAvailableChannel(string key) =>
        UpdateChannels.TryParse(key, out var channel) && UpdateChannels.Info(channel).Available;

    private static string? NullIfEmpty(string? text) => string.IsNullOrEmpty(text) ? null : text;

    private T Read<T>(string name, T fallback, Func<T, bool> isValid, string expected)
    {
        if (!_root.TryGetPropertyValue(name, out var node))
        {
            return fallback;
        }

        if (node is JsonValue json && json.TryGetValue<T>(out var value) && isValid(value))
        {
            return value;
        }

        Warn(name, expected);
        return fallback;
    }

    private void Warn(string name, string expected) =>
        _log.Warn($"{_file}: field '{_prefix}{name}' should be {expected}; using the default");
}
