using ECS3DLauncher.Services;

namespace ECS3DLauncher.Shell;

public sealed record UpdateChannelItem(UpdateChannel Channel, string DisplayName, bool IsEnabled)
{
    public string Label => IsEnabled ? DisplayName : DisplayName + " (coming later)";
}
