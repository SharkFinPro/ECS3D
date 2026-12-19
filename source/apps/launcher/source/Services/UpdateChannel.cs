namespace ECS3DLauncher.Services;

public enum UpdateChannel
{
    Nightly,
    Stable,
}

public sealed record UpdateChannelInfo(UpdateChannel Channel, string Key, string DisplayName, bool Available);