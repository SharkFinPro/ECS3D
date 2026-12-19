using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public sealed class PackageDownloader
{
    private const int BufferSize = 81920;
    private const long ProgressStep = 1024 * 1024;

    public async Task DownloadAsync(Func<CancellationToken, Task<Stream>> open, string destinationFile,
        long expectedSize, string expectedSha256, IProgress<DownloadProgress>? progress,
        CancellationToken cancellationToken)
    {
        ArgumentNullException.ThrowIfNull(open);
        Validate(destinationFile, expectedSize, expectedSha256);

        var directory = Path.GetDirectoryName(Path.GetFullPath(destinationFile));
        if (!string.IsNullOrEmpty(directory))
        {
            Directory.CreateDirectory(directory);
        }

        var source = await open(cancellationToken)
            ?? throw new InvalidOperationException("The download source did not return a stream.");
        try
        {
            // Opened outside the cleanup below: a .part that this call could not create is not this call's to delete.
            var target = new FileStream(destinationFile + ".part", FileMode.Create, FileAccess.Write, FileShare.None);
            await PublishAsync(source, target, destinationFile, expectedSize, expectedSha256, progress,
                cancellationToken);
        }
        finally
        {
            await DisposeQuietly(source);
        }
    }

    private static async Task PublishAsync(Stream source, FileStream target, string destinationFile,
        long expectedSize, string expectedSha256, IProgress<DownloadProgress>? progress,
        CancellationToken cancellationToken)
    {
        var partFile = destinationFile + ".part";
        try
        {
            string actualHash;
            await using (target)
            {
                actualHash = await CopyAsync(source, target, expectedSize, progress, cancellationToken);
            }

            if (!string.Equals(actualHash, expectedSha256, StringComparison.OrdinalIgnoreCase))
            {
                throw new PackageVerificationException("The download's checksum does not match the release.");
            }

            File.Move(partFile, destinationFile, overwrite: true);
        }
        catch
        {
            DeleteQuietly(partFile);
            throw;
        }
    }

    private static async Task<string> CopyAsync(Stream source, Stream target, long expectedSize,
        IProgress<DownloadProgress>? progress, CancellationToken cancellationToken)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        long received = 0;
        long lastReported = 0;
        var buffer = new byte[BufferSize];

        int count;
        while ((count = await source.ReadAsync(buffer, cancellationToken)) > 0)
        {
            received += count;
            if (received > expectedSize)
            {
                throw new PackageVerificationException(
                    $"The download is {received - expectedSize} bytes larger than expected.");
            }

            hash.AppendData(buffer, 0, count);
            await target.WriteAsync(buffer.AsMemory(0, count), cancellationToken);
            if (received - lastReported >= ProgressStep)
            {
                lastReported = received;
                progress?.Report(new DownloadProgress(received, expectedSize));
            }
        }

        if (received != expectedSize)
        {
            throw new PackageVerificationException(
                $"The download is {expectedSize - received} bytes smaller than expected.");
        }

        if (lastReported != received)
        {
            progress?.Report(new DownloadProgress(received, expectedSize));
        }

        return Convert.ToHexStringLower(hash.GetHashAndReset());
    }

    private static void Validate(string destinationFile, long expectedSize, string expectedSha256)
    {
        if (string.IsNullOrWhiteSpace(destinationFile))
        {
            throw new ArgumentException("A destination file is required.", nameof(destinationFile));
        }

        if (expectedSize <= 0)
        {
            throw new ArgumentException("The expected size must be positive.", nameof(expectedSize));
        }

        if (expectedSha256 is not { Length: 64 } || !expectedSha256.All(Uri.IsHexDigit))
        {
            throw new ArgumentException("The expected checksum must be 64 hex digits.", nameof(expectedSha256));
        }
    }

    // A dispose error must not replace a failure in flight, and after a verified copy it changes nothing.
    private static async Task DisposeQuietly(Stream source)
    {
        try
        {
            await source.DisposeAsync();
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or NotSupportedException
                                       or UnauthorizedAccessException)
        {
            return;
        }
    }

    private static void DeleteQuietly(string path)
    {
        try
        {
            File.Delete(path);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Best effort: the original failure is the one worth reporting.
            return;
        }
    }
}