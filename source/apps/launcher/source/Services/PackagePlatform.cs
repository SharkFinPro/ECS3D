using System.Runtime.InteropServices;

namespace ECS3DLauncher.Services;

public static class PackagePlatform
{
    public static string WindowsX64 => "windows-x64";
    public static string LinuxX64 => "linux-x64";
    public static string MacOsArm64 => "macos-arm64";

    public static string? For(HostOs os, Architecture architecture) => (os, architecture) switch
    {
        (HostOs.Windows, Architecture.X64) => WindowsX64,
        (HostOs.Linux, Architecture.X64) => LinuxX64,
        (HostOs.MacOs, Architecture.Arm64) => MacOsArm64,
        _ => null,
    };

    public static string? Current() => For(HostOsDetector.Current(), RuntimeInformation.OSArchitecture);
}