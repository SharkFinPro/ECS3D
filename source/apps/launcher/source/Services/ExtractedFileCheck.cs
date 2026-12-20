using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;

namespace ECS3DLauncher.Services;

internal enum ExtractedEntryKind
{
    File,
    Directory,
    Link,
}

internal sealed record ExtractedEntry(string Path, ExtractedEntryKind Kind, long Length, bool Readable);

// Windows Defender can block or delete a file right after it is written, so the swap must not start until every
// extracted file still exists, has the archive's length and can be opened.
internal static class ExtractedFileCheck
{
    private const int VirusInfected = 225;
    private const int VirusDeleted = 226;

    public static void Verify(IEnumerable<ExtractedEntry> entries, string stagingDirectory, Action<string>? probe,
        CancellationToken cancellationToken)
    {
        var canRead = probe ?? ProbeReadable;
        foreach (var entry in entries)
        {
            cancellationToken.ThrowIfCancellationRequested();
            CheckEntry(entry, ResolveInside(stagingDirectory, entry.Path), canRead);
        }
    }

    private static string ResolveInside(string stagingDirectory, string entryPath)
    {
        var root = System.IO.Path.TrimEndingDirectorySeparator(System.IO.Path.GetFullPath(stagingDirectory));
        var full = System.IO.Path.GetFullPath(System.IO.Path.Combine(root, entryPath));
        var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        if (string.Equals(System.IO.Path.TrimEndingDirectorySeparator(full), root, comparison))
        {
            return root;
        }

        if (!full.StartsWith(root + System.IO.Path.DirectorySeparatorChar, comparison))
        {
            throw new PackageVerificationException($"{entryPath} points outside the extraction folder.");
        }

        return full;
    }

    private static void CheckEntry(ExtractedEntry entry, string fullPath, Action<string> canRead)
    {
        switch (entry.Kind)
        {
            case ExtractedEntryKind.Directory:
                if (!Directory.Exists(fullPath))
                {
                    throw Unreadable(entry.Path, "the folder is missing");
                }

                break;
            case ExtractedEntryKind.Link:
                var link = new FileInfo(fullPath);
                if (!link.Exists && link.LinkTarget == null)
                {
                    throw Unreadable(entry.Path, "the link is missing");
                }

                break;
            default:
                CheckFile(entry, fullPath, canRead);
                break;
        }
    }

    private static void CheckFile(ExtractedEntry entry, string fullPath, Action<string> canRead)
    {
        var file = new FileInfo(fullPath);
        if (!file.Exists)
        {
            throw new PackageVerificationException($"{entry.Path} disappeared after extraction; security software "
                + "may have removed it. The update was not installed. The file may be a false positive; "
                + "consider reporting this release.");
        }

        if (file.Length != entry.Length)
        {
            throw Unreadable(entry.Path, $"expected {entry.Length} bytes but found {file.Length}");
        }

        if (!entry.Readable)
        {
            return;
        }

        try
        {
            canRead(fullPath);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw IsBlockedBySecurity(ex)
                ? new PackageVerificationException(
                    $"Windows security blocked {entry.Path}. The update was not installed. The file may be a "
                    + "false positive; consider reporting this release.", ex)
                : new PackageVerificationException(
                    $"{entry.Path} could not be read after extraction: {ex.Message}", ex);
        }
    }

    private static bool IsBlockedBySecurity(Exception ex)
        => (ex.HResult & 0xFFFF) is VirusInfected or VirusDeleted;

    private static PackageVerificationException Unreadable(string path, string reason)
        => new($"{path} could not be read after extraction: {reason}");

    private static void ProbeReadable(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        _ = stream.ReadByte();
    }
}
