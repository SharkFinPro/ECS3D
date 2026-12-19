using System;
using System.IO;
using System.Security.Cryptography;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherPackageDownloaderTests : IDisposable
{
  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-download-" + Guid.NewGuid().ToString("N"));
  private readonly PackageDownloader _downloader = new();

  public LauncherPackageDownloaderTests() => Directory.CreateDirectory(_dir);

  public void Dispose()
  {
    if (Directory.Exists(_dir))
    {
      Directory.Delete(_dir, recursive: true);
    }
  }

  private string Dest => Path.Combine(_dir, "nested", "package.zip");

  private static byte[] Body(int size)
  {
    var data = new byte[size];
    new Random(7).NextBytes(data);
    return data;
  }

  private static string Hash(byte[] data) => Convert.ToHexStringLower(SHA256.HashData(data));

  private Task Download(Func<CancellationToken, Task<Stream>> open, long size, string sha,
    IProgress<DownloadProgress>? progress = null, CancellationToken token = default)
    => _downloader.DownloadAsync(open, Dest, size, sha, progress, token);

  private static Func<CancellationToken, Task<Stream>> Open(Stream stream) => _ => Task.FromResult(stream);

  private sealed class SyncProgress : IProgress<DownloadProgress>
  {
    public readonly System.Collections.Generic.List<DownloadProgress> Reports = new();
    public void Report(DownloadProgress value) => Reports.Add(value);
  }

  private sealed class ProbeStream : Stream
  {
    private readonly long _length;
    private readonly long _failAt;
    private readonly Action? _atFailPoint;
    public long Position2;
    public int Reads;
    public bool Disposed;
    private readonly bool _throwOnDispose;

    public ProbeStream(long length, long failAt = -1, Action? atFailPoint = null, bool throwOnDispose = false)
    {
      _throwOnDispose = throwOnDispose;
      _length = length;
      _failAt = failAt;
      _atFailPoint = atFailPoint;
    }

    public override bool CanRead => true;
    public override bool CanSeek => false;
    public override bool CanWrite => false;
    public override long Length => _length;
    public override long Position { get => Position2; set => throw new NotSupportedException(); }
    public override void Flush() { }
    public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();
    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

    public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
    {
      cancellationToken.ThrowIfCancellationRequested();
      if (_failAt >= 0 && Position2 >= _failAt)
      {
        _atFailPoint?.Invoke();
        cancellationToken.ThrowIfCancellationRequested();
        throw new IOException("connection reset");
      }

      Reads++;
      var count = (int)Math.Min(Math.Min(buffer.Length, 4096), _length - Position2);
      buffer.Span[..count].Fill(1);
      Position2 += count;
      return ValueTask.FromResult(count);
    }

    protected override void Dispose(bool disposing)
    {
      Disposed = true;
      base.Dispose(disposing);
      if (_throwOnDispose)
      {
        throw new IOException("dispose failed");
      }
    }
  }

  [Fact]
  public async Task ExactBodyIsWrittenAndVerified()
  {
    var body = Body(300_000);
    await Download(Open(new MemoryStream(body)), body.Length, Hash(body));

    Assert.Equal(body, File.ReadAllBytes(Dest));
    Assert.False(File.Exists(Dest + ".part"));
  }

  [Fact]
  public async Task UpperCaseExpectedHashIsAccepted()
  {
    var body = Body(1000);
    await Download(Open(new MemoryStream(body)), body.Length, Hash(body).ToUpperInvariant());

    Assert.Equal(body, File.ReadAllBytes(Dest));
  }

  [Fact]
  public async Task ExistingDestinationIsReplaced()
  {
    Directory.CreateDirectory(Path.GetDirectoryName(Dest)!);
    File.WriteAllText(Dest, "old");
    var body = Body(2000);

    await Download(Open(new MemoryStream(body)), body.Length, Hash(body));

    Assert.Equal(body, File.ReadAllBytes(Dest));
  }

  [Fact]
  public async Task ProgressIsReportedOncePerMebibyteAndOnceAtTheEnd()
  {
    var body = Body(3 * 1024 * 1024);
    var progress = new SyncProgress();

    await Download(Open(new MemoryStream(body)), body.Length, Hash(body), progress);

    // Full 81920-byte reads cross each 1 MiB step on the 13th and 26th read; the tail is the final report.
    Assert.Equal(
      new[] { new DownloadProgress(13 * 81920, body.Length), new DownloadProgress(26 * 81920, body.Length),
        new DownloadProgress(body.Length, body.Length) },
      progress.Reports);
    Assert.Equal(1.0, progress.Reports[^1].Fraction);
  }

  [Fact]
  public async Task BodyEndingOnAReportBoundaryReportsOnce()
  {
    var body = Body(1024 * 1024);
    var progress = new SyncProgress();

    await Download(Open(new MemoryStream(body)), body.Length, Hash(body), progress);

    Assert.Equal(new[] { new DownloadProgress(body.Length, body.Length) }, progress.Reports);
  }
  [Fact]
  public void FractionIsClampedAndZeroWithoutTotal()
  {
    Assert.Equal(0.0, new DownloadProgress(5, 0).Fraction);
    Assert.Equal(0.5, new DownloadProgress(5, 10).Fraction);
    Assert.Equal(1.0, new DownloadProgress(15, 10).Fraction);
  }

  private async Task AssertRejected(Func<CancellationToken, Task<Stream>> open, long size, string sha, string message,
    ProbeStream? probe = null)
  {
    Directory.CreateDirectory(Path.GetDirectoryName(Dest)!);
    var existing = Body(50);
    File.WriteAllBytes(Dest, existing);

    var ex = await Assert.ThrowsAsync<PackageVerificationException>(() => Download(open, size, sha));

    Assert.Contains(message, ex.Message);
    Assert.False(File.Exists(Dest + ".part"));
    Assert.Equal(existing, File.ReadAllBytes(Dest));
    if (probe != null)
    {
      Assert.True(probe.Disposed);
    }
  }

  [Fact]
  public async Task ShortBodyIsRejected()
  {
    var body = Body(1000);
    var probe = new ProbeStream(900);
    await AssertRejected(Open(probe), body.Length, Hash(body), "100 bytes smaller", probe);
  }

  [Fact]
  public async Task LongBodyIsRejectedWithoutReadingItAll()
  {
    var body = Body(1000);
    var probe = new ProbeStream(100L * 1024 * 1024);
    await AssertRejected(Open(probe), 1000, Hash(body), "larger than expected", probe);

    Assert.True(probe.Position2 < 1_000_000);
  }

  [Fact]
  public async Task WrongHashIsRejected()
  {
    var body = Body(1000);
    var probe = new ProbeStream(1000);
    await AssertRejected(Open(probe), 1000, Hash(body), "checksum does not match", probe);
  }

  [Fact]
  public async Task CancellationMidStreamCleansUp()
  {
    using var cts = new CancellationTokenSource();
    var probe = new ProbeStream(100_000, 8192, () => cts.Cancel());
    Directory.CreateDirectory(Path.GetDirectoryName(Dest)!);
    File.WriteAllText(Dest, "old");

    await Assert.ThrowsAnyAsync<OperationCanceledException>(
      () => Download(Open(probe), 100_000, Hash(Body(10)), token: cts.Token));

    Assert.False(File.Exists(Dest + ".part"));
    Assert.Equal("old", File.ReadAllText(Dest));
    Assert.True(probe.Disposed);
  }

  [Fact]
  public async Task IoErrorMidReadPropagatesAndCleansUp()
  {
    var probe = new ProbeStream(100_000, 8192);

    await Assert.ThrowsAsync<IOException>(() => Download(Open(probe), 100_000, Hash(Body(10))));

    Assert.False(File.Exists(Dest + ".part"));
    Assert.False(File.Exists(Dest));
    Assert.True(probe.Disposed);
  }

  [Fact]
  public async Task SourceIsDisposedOnSuccess()
  {
    var probe = new ProbeStream(1000);

    await Download(Open(probe), 1000, Hash(FilledBytes(1000)));

    Assert.True(probe.Disposed);
  }

  private static byte[] FilledBytes(int size)
  {
    var data = new byte[size];
    Array.Fill(data, (byte)1);
    return data;
  }

  [Fact]
  public async Task DisposeFailureDoesNotMaskTheReadFailure()
  {
    var probe = new ProbeStream(100_000, 8192, throwOnDispose: true);

    var ex = await Assert.ThrowsAsync<IOException>(() => Download(Open(probe), 100_000, Hash(Body(10))));

    Assert.Equal("connection reset", ex.Message);
    Assert.False(File.Exists(Dest + ".part"));
  }

  [Fact]
  public async Task DisposeFailureAfterAVerifiedCopyIsIgnored()
  {
    var probe = new ProbeStream(1000, throwOnDispose: true);

    await Download(Open(probe), 1000, Hash(FilledBytes(1000)));

    Assert.Equal(FilledBytes(1000), File.ReadAllBytes(Dest));
  }

  [Fact]
  public async Task NullStreamIsRejected()
  {
    await Assert.ThrowsAsync<InvalidOperationException>(() => Download(_ => Task.FromResult<Stream>(null!), 10,
      Hash(Body(10))));

    Assert.False(File.Exists(Dest + ".part"));
  }

  [Fact]
  public async Task OpenFailurePropagatesWithoutLeavingFiles()
  {
    await Assert.ThrowsAsync<IOException>(() => Download(_ => throw new IOException("no route"), 10, Hash(Body(10))));

    Assert.False(File.Exists(Dest + ".part"));
    Assert.False(File.Exists(Dest));
  }

  [Fact]
  public async Task PartFileHeldByAnotherDownloadIsLeftAlone()
  {
    Directory.CreateDirectory(Path.GetDirectoryName(Dest)!);
    using var held = new FileStream(Dest + ".part", FileMode.Create, FileAccess.ReadWrite, FileShare.None);
    held.WriteByte(42);
    held.Flush();
    var probe = new ProbeStream(1000);

    var ex = await Record.ExceptionAsync(() => Download(Open(probe), 1000, Hash(FilledBytes(1000))));

    if (ex == null)
    {
      return; // File sharing is advisory on this OS, so the second open did not fail.
    }

    Assert.IsAssignableFrom<IOException>(ex);
    Assert.True(File.Exists(Dest + ".part"));
    held.Position = 0;
    Assert.Equal(42, held.ReadByte());
    Assert.True(probe.Disposed);
  }
  [Theory]
  [InlineData("", 10, "0000000000000000000000000000000000000000000000000000000000000000")]
  [InlineData("x", 0, "0000000000000000000000000000000000000000000000000000000000000000")]
  [InlineData("x", -1, "0000000000000000000000000000000000000000000000000000000000000000")]
  [InlineData("x", 10, "abc")]
  [InlineData("x", 10, "zz00000000000000000000000000000000000000000000000000000000000000")]
  public async Task InvalidArgumentsAreRejected(string path, long size, string sha)
  {
    var full = path.Length == 0 ? "" : Path.Combine(_dir, path);
    await Assert.ThrowsAsync<ArgumentException>(
      () => _downloader.DownloadAsync(Open(new MemoryStream()), full, size, sha, null, CancellationToken.None));
  }
}