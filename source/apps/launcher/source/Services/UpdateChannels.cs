using System;
using System.Collections.Generic;

namespace ECS3DLauncher.Services;

public static class UpdateChannels
{
    private static readonly UpdateChannelInfo[] Infos =
    [
        new(UpdateChannel.Nightly, "nightly", "Nightly", true),
        new(UpdateChannel.Stable, "stable", "Stable", false),
    ];

    public static IReadOnlyList<UpdateChannelInfo> All => Infos;

    public static UpdateChannelInfo Info(UpdateChannel channel)
    {
        foreach (var info in Infos)
        {
            if (info.Channel == channel)
            {
                return info;
            }
        }

        throw new ArgumentOutOfRangeException(nameof(channel), channel, "Unknown update channel.");
    }

    public static string Key(UpdateChannel channel) => Info(channel).Key;

    public static bool TryParse(string? key, out UpdateChannel channel)
    {
        foreach (var info in Infos)
        {
            if (string.Equals(info.Key, key, StringComparison.Ordinal))
            {
                channel = info.Channel;
                return true;
            }
        }

        channel = UpdateChannel.Nightly;
        return false;
    }
}