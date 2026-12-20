using System;
using System.Formats.Tar;
using System.IO;
using System.IO.Compression;
using System.Threading;

namespace ECS3DLauncher.Services;

public static class PackageExtractor
{
    private const string ManifestName = "build.json";

    public static string ExtractToStaging(string archivePath, string stagingDirectory,
        CancellationToken cancellationToken)
        => ExtractToStaging(archivePath, stagingDirectory, cancellationToken, null, null, null, null);

    // The seams let tests act in the middle of an extraction: wrapTarSource and onZipEntry while reading,
    // afterExtract (given the staging folder) before the file check, and probe in place of opening each file.
    internal static string ExtractToStaging(string archivePath, string stagingDirectory,
        CancellationToken cancellationToken, Func<Stream, Stream>? wrapTarSource, Action? onZipEntry,
        Action<string>? afterExtract, Action<string>? probe)
    {
        var name = Path.GetFileName(archivePath);
        var isZip = archivePath.EndsWith(".zip", StringComparison.OrdinalIgnoreCase);
        if (!isZip && !archivePath.EndsWith(".tar.gz", StringComparison.OrdinalIgnoreCase))
        {
            throw new PackageVerificationException($"{name} is not a supported package type.");
        }

        if (IsInside(Path.GetFullPath(stagingDirectory), Path.GetFullPath(archivePath)))
        {
            throw new ArgumentException("The archive must not be inside the staging folder.", nameof(archivePath));
        }

        if (!File.Exists(archivePath))
        {
            throw new PackageVerificationException($"{name} was not found.");
        }

        ClearStaging(stagingDirectory);
        try
        {
            cancellationToken.ThrowIfCancellationRequested();
            Directory.CreateDirectory(stagingDirectory);
            if (isZip)
            {
                ExtractZip(archivePath, stagingDirectory, cancellationToken, onZipEntry);
            }
            else
            {
                ExtractTar(archivePath, stagingDirectory, cancellationToken, wrapTarSource);
            }

            var root = FindPackageRoot(stagingDirectory, name);
            afterExtract?.Invoke(stagingDirectory);
            var listed = isZip
                ? ArchiveEntryLister.ListZip(archivePath, cancellationToken)
                : ArchiveEntryLister.ListTar(archivePath, cancellationToken);
            ExtractedFileCheck.Verify(listed, stagingDirectory, probe, cancellationToken);
            return root;
        }
        catch (PackageVerificationException ex)
        {
            if (DeleteQuietly(stagingDirectory))
            {
                throw;
            }

            throw new PackageVerificationException(
                $"{ex.Message} The staging folder could not be removed: {stagingDirectory}", ex);
        }
        catch (Exception ex) when (IsArchiveFault(ex))
        {
            DeleteQuietly(stagingDirectory);
            throw new PackageVerificationException($"{name} could not be extracted: {ex.Message}", ex);
        }
        catch
        {
            DeleteQuietly(stagingDirectory);
            throw;
        }
    }

    private static bool IsArchiveFault(Exception ex)
        => ex is IOException or InvalidDataException or FormatException or UnauthorizedAccessException
            or InvalidOperationException or NotSupportedException or ArgumentException;

    private static void ClearStaging(string stagingDirectory)
    {
        try
        {
            if (Directory.Exists(stagingDirectory))
            {
                Directory.Delete(stagingDirectory, recursive: true);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new PackageVerificationException(
                $"The staging folder {stagingDirectory} could not be cleared: {ex.Message}", ex);
        }
    }

    internal static bool IsInside(string directory, string path)
    {
        var prefix = Path.TrimEndingDirectorySeparator(directory) + Path.DirectorySeparatorChar;
        var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        return path.StartsWith(prefix, comparison);
    }

    private static void ExtractZip(string archivePath, string stagingDirectory, CancellationToken cancellationToken,
        Action? onEntry)
    {
        var root = Path.GetFullPath(stagingDirectory);
        using var archive = ZipFile.OpenRead(archivePath);
        foreach (var entry in archive.Entries)
        {
            cancellationToken.ThrowIfCancellationRequested();
            onEntry?.Invoke();
            var destination = Path.GetFullPath(Path.Combine(root, entry.FullName));
            if (!IsInside(root, destination))
            {
                throw new IOException($"The entry {entry.FullName} points outside the destination folder.");
            }

            if (entry.FullName.EndsWith('/') || entry.FullName.EndsWith('\\'))
            {
                Directory.CreateDirectory(destination);
                continue;
            }

            Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
            entry.ExtractToFile(destination, overwrite: false);
        }
    }

    private static void ExtractTar(string archivePath, string stagingDirectory, CancellationToken cancellationToken,
        Func<Stream, Stream>? wrapSource)
    {
        using var file = File.OpenRead(archivePath);
        using var gzip = new GZipStream(file, CompressionMode.Decompress);
        var source = wrapSource?.Invoke(gzip) ?? gzip;
        TarFile.ExtractToDirectoryAsync(source, stagingDirectory, overwriteFiles: false, cancellationToken)
            .GetAwaiter().GetResult();
    }

    internal static string FindPackageRoot(string stagingDirectory, string name)
    {
        var entries = Directory.GetFileSystemEntries(stagingDirectory);
        var root = entries.Length == 1 ? new DirectoryInfo(entries[0]) : null;
        if (root is not { Exists: true, LinkTarget: null })
        {
            throw new PackageVerificationException($"{name} must contain exactly one top-level folder.");
        }

        var manifest = new FileInfo(Path.Combine(root.FullName, ManifestName));
        if (!manifest.Exists || manifest.LinkTarget != null)
        {
            throw new PackageVerificationException($"{name} does not contain a {ManifestName} file.");
        }

        return root.FullName;
    }

    private static bool DeleteQuietly(string directory)
    {
        try
        {
            Directory.Delete(directory, recursive: true);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Best effort: the original failure is the one worth reporting.
            return false;
        }
    }
}