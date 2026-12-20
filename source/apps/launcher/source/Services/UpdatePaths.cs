using System;
using System.IO;

namespace ECS3DLauncher.Services;

internal static class UpdatePaths
{
    public static StringComparison ComparisonFor(HostOs os) =>
        os == HostOs.Linux ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase;

    // The trailing separator keeps /opt/ecs3d2 from counting as inside /opt/ecs3d.
    public static bool IsInside(string root, string path, HostOs os)
    {
        string full = Path.GetFullPath(root);
        string prefix = Path.EndsInDirectorySeparator(full) ? full : full + Path.DirectorySeparatorChar;
        return Path.GetFullPath(path).StartsWith(prefix, ComparisonFor(os));
    }
}