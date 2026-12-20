using System;
using System.Collections.Generic;
using System.Formats.Tar;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Threading;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherPackageExtractorTests : IDisposable
{
  private const string Top = "ECS3D-test-linux-x64";

  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-extract-" + Guid.NewGuid().ToString("N"));
  private readonly string _work;

  public LauncherPackageExtractorTests()
  {
    _work = Path.Combine(_dir, "work");
    Directory.CreateDirectory(_work);
  }

  public void Dispose()
  {
    if (Directory.Exists(_dir))
    {
      Directory.Delete(_dir, recursive: true);
    }
  }

  private string Staging => Path.Combine(_work, "staging");

  private string Archive(string name) => Path.Combine(_dir, name);

  private static readonly string[] ValidFiles = { Top + "/build.json", Top + "/ECS3DEditor", Top + "/lib/data.txt" };

  private static Stream Content(string name) => new MemoryStream(Encoding.UTF8.GetBytes("content of " + name));

  private string MakeZip(IEnumerable<string> entries, string fileName = "pkg.zip")
  {
    var path = Archive(fileName);
    using var stream = File.Create(path);
    using var zip = new ZipArchive(stream, ZipArchiveMode.Create);
    foreach (var name in entries)
    {
      if (name.EndsWith('/'))
      {
        zip.CreateEntry(name);
        continue;
      }

      using var writer = new StreamWriter(zip.CreateEntry(name).Open());
      writer.Write("content of " + name);
    }

    return path;
  }

  private string MakeTar(IEnumerable<string> entries, Action<TarWriter>? extra = null, string fileName = "pkg.tar.gz")
  {
    var path = Archive(fileName);
    using var stream = File.Create(path);
    using var gzip = new GZipStream(stream, CompressionLevel.Fastest);
    using var tar = new TarWriter(gzip, TarEntryFormat.Pax, leaveOpen: false);
    foreach (var name in entries)
    {
      tar.WriteEntry(name.EndsWith('/')
        ? new PaxTarEntry(TarEntryType.Directory, name)
        : new PaxTarEntry(TarEntryType.RegularFile, name) { DataStream = Content(name) });
    }

    extra?.Invoke(tar);
    return path;
  }

  private string Extract(string archive) => PackageExtractor.ExtractToStaging(archive, Staging, CancellationToken.None);

  private void AssertRejected(string archive)
  {
    Assert.Throws<PackageVerificationException>(() => Extract(archive));
    Assert.Empty(Directory.GetFileSystemEntries(_work));
  }

  [Fact]
  public void ZipExtractsToItsTopFolder()
  {
    var root = Extract(MakeZip(ValidFiles));

    Assert.Equal(Path.GetFullPath(Path.Combine(Staging, Top)), root);
    Assert.Equal("content of " + Top + "/build.json", File.ReadAllText(Path.Combine(root, "build.json")));
    Assert.True(File.Exists(Path.Combine(root, "lib", "data.txt")));
  }

  [Fact]
  public void TarGzExtractsToItsTopFolder()
  {
    var root = Extract(MakeTar(ValidFiles));

    Assert.Equal(Path.GetFullPath(Path.Combine(Staging, Top)), root);
    Assert.Equal("content of " + Top + "/build.json", File.ReadAllText(Path.Combine(root, "build.json")));
    Assert.True(File.Exists(Path.Combine(root, "lib", "data.txt")));
  }

  [Fact]
  public void ExtensionIsMatchedIgnoringCase()
  {
    var root = Extract(MakeZip(ValidFiles, "PKG.ZIP"));

    Assert.True(File.Exists(Path.Combine(root, "build.json")));
  }

  [Fact]
  public void StaleStagingIsReplaced()
  {
    Directory.CreateDirectory(Staging);
    var stale = Path.Combine(Staging, "stale.txt");
    File.WriteAllText(stale, "old");

    Extract(MakeZip(ValidFiles));

    Assert.False(File.Exists(stale));
  }

  [Fact]
  public void TarKeepsExecuteBitAndRelativeSymlinks()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Unix modes and symlinks only exist on Unix file systems.
    }

    var archive = MakeTar(ValidFiles, tar =>
    {
      tar.WriteEntry(new PaxTarEntry(TarEntryType.RegularFile, Top + "/ECS3DServer")
      {
        DataStream = Content("server"),
        Mode = (UnixFileMode)Convert.ToInt32("755", 8),
      });
      tar.WriteEntry(new PaxTarEntry(TarEntryType.RegularFile, Top + "/libglfw.so.3") { DataStream = Content("lib") });
      tar.WriteEntry(new PaxTarEntry(TarEntryType.SymbolicLink, Top + "/libglfw.so") { LinkName = "libglfw.so.3" });
    });

    var root = Extract(archive);

    Assert.True(File.GetUnixFileMode(Path.Combine(root, "ECS3DServer")).HasFlag(UnixFileMode.UserExecute));
    var link = new FileInfo(Path.Combine(root, "libglfw.so"));
    Assert.Equal("libglfw.so.3", link.LinkTarget);
  }

  [Fact]
  public void TwoTopLevelFoldersAreRejected()
  {
    AssertRejected(MakeZip(ValidFiles.Append("Other/file.txt")));
  }

  [Fact]
  public void TopLevelFileBesideFolderIsRejected()
  {
    AssertRejected(MakeTar(ValidFiles.Append("stray.txt")));
  }

  [Fact]
  public void MissingManifestIsRejected()
  {
    AssertRejected(MakeZip(new[] { Top + "/ECS3DEditor" }));
  }

  [Fact]
  public void ZipEntryEscapingStagingIsRejected()
  {
    var archive = MakeZip(ValidFiles.Append("../evil"));

    AssertRejected(archive);
  }

  [Fact]
  public void TarEntryEscapingStagingIsRejected()
  {
    AssertRejected(MakeTar(ValidFiles.Append("../evil")));
  }

  [Fact]
  public void TarSymlinkEscapingStagingIsRejected()
  {
    var archive = MakeTar(ValidFiles, tar =>
      tar.WriteEntry(new PaxTarEntry(TarEntryType.SymbolicLink, Top + "/escape") { LinkName = "../../outside" }));

    AssertRejected(archive);
  }

  [Fact]
  public void CorruptArchivesAreRejected()
  {
    var zip = MakeZip(ValidFiles);
    var tar = MakeTar(ValidFiles);
    foreach (var path in new[] { zip, tar })
    {
      var bytes = File.ReadAllBytes(path);
      File.WriteAllBytes(path, bytes[..(bytes.Length / 2)]);
      AssertRejected(path);
    }
  }

  [Fact]
  public void UnknownExtensionIsRejected()
  {
    var path = Archive("pkg.rar");
    File.WriteAllText(path, "x");

    AssertRejected(path);
  }

  [Fact]
  public void BlockDeviceEntryIsRejected()
  {
    AssertRejected(MakeTar(ValidFiles, tar => tar.WriteEntry(new PaxTarEntry(TarEntryType.BlockDevice, Top + "/dev"))));
  }

  [Fact]
  public void NonGzipTarIsRejected()
  {
    var path = Archive("pkg.tar.gz");
    File.WriteAllText(path, "this is not gzip data at all");

    AssertRejected(path);
  }

  [Fact]
  public void CancelledTokenStopsAndCleansUp()
  {
    using var cts = new CancellationTokenSource();
    cts.Cancel();

    Assert.ThrowsAny<OperationCanceledException>(
      () => PackageExtractor.ExtractToStaging(MakeTar(ValidFiles), Staging, cts.Token));
    Assert.Empty(Directory.GetFileSystemEntries(_work));
  }

  private static string[] ManyFiles() => Enumerable.Range(0, 40).Select(i => Top + "/f" + i)
    .Append(Top + "/build.json").ToArray();

  [Fact]
  public void ZipExtractionObservesCancellationBetweenEntries()
  {
    using var cts = new CancellationTokenSource();
    var seen = 0;
    var archive = MakeZip(ManyFiles());

    Assert.ThrowsAny<OperationCanceledException>(() => PackageExtractor.ExtractToStaging(archive, Staging, cts.Token,
      null, () =>
      {
        if (++seen == 3)
        {
          cts.Cancel();
        }
      }, null, null));

    Assert.Equal(3, seen);
    Assert.Empty(Directory.GetFileSystemEntries(_work));
  }

  [Fact]
  public void TarExtractionObservesCancellationWhileReading()
  {
    using var cts = new CancellationTokenSource();
    var archive = MakeTar(ManyFiles());

    Assert.ThrowsAny<OperationCanceledException>(() => PackageExtractor.ExtractToStaging(archive, Staging, cts.Token,
      inner => new CancelingStream(inner, cts, 2000), null, null, null));

    Assert.Empty(Directory.GetFileSystemEntries(_work));
  }

  [Fact]
  public void SeamsDoNotChangeAnUncancelledExtraction()
  {
    using var cts = new CancellationTokenSource();
    var root = PackageExtractor.ExtractToStaging(MakeTar(ManyFiles()), Staging, cts.Token,
      inner => new CancelingStream(inner, cts, long.MaxValue), null, null, null);

    Assert.True(File.Exists(Path.Combine(root, "f39")));
  }

  private sealed class CancelingStream : Stream
  {
    private readonly Stream _inner;
    private readonly CancellationTokenSource _cts;
    private readonly long _after;
    private long _total;

    public CancelingStream(Stream inner, CancellationTokenSource cts, long after)
    {
      _inner = inner;
      _cts = cts;
      _after = after;
    }

    public override bool CanRead => true;
    public override bool CanSeek => false;
    public override bool CanWrite => false;
    public override long Length => throw new NotSupportedException();
    public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
    public override void Flush() { }
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();
    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

    private int Counted(int read)
    {
      _total += read;
      if (_total > _after)
      {
        _cts.Cancel();
      }

      return read;
    }

    public override int Read(byte[] buffer, int offset, int count)
    {
      _cts.Token.ThrowIfCancellationRequested();
      return Counted(_inner.Read(buffer, offset, count));
    }

    public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
    {
      cancellationToken.ThrowIfCancellationRequested();
      return Counted(await _inner.ReadAsync(buffer, cancellationToken));
    }
  }

  [Fact]
  public void ArchiveInsideStagingIsRefusedAndKept()
  {
    var archive = Path.Combine(Staging, "pkg.zip");
    Directory.CreateDirectory(Staging);
    MakeZip(ValidFiles);
    File.Move(Archive("pkg.zip"), archive);

    Assert.Throws<ArgumentException>(() => Extract(archive));

    Assert.True(File.Exists(archive));
  }

  [Fact]
  public void MissingArchiveIsRejectedWithoutCreatingStaging()
  {
    var ex = Assert.Throws<PackageVerificationException>(() => Extract(Archive("absent.zip")));

    Assert.Contains("absent.zip", ex.Message);
    Assert.Empty(Directory.GetFileSystemEntries(_work));
  }

  [Fact]
  public void LockedStaleStagingIsRejected()
  {
    if (!OperatingSystem.IsWindows())
    {
      return; // Only Windows refuses to delete a file that another handle holds open.
    }

    Directory.CreateDirectory(Staging);
    using var held = new FileStream(Path.Combine(Staging, "held.txt"), FileMode.Create, FileAccess.Write, FileShare.None);

    var ex = Assert.Throws<PackageVerificationException>(() => Extract(MakeZip(ValidFiles)));

    Assert.Contains("could not be cleared", ex.Message);
  }

  private const string Victim = Top + "/ECS3DEditor";

  private string Archive(bool zip) => zip ? MakeZip(ValidFiles) : MakeTar(ValidFiles);

  private string ExtractWith(string archive, Action<string>? afterExtract, Action<string>? probe,
    CancellationToken token = default)
    => PackageExtractor.ExtractToStaging(archive, Staging, token, null, null, afterExtract, probe);

  private PackageVerificationException AssertCheckFails(bool zip, Action<string>? afterExtract, Action<string>? probe)
  {
    var ex = Assert.Throws<PackageVerificationException>(() => ExtractWith(Archive(zip), afterExtract, probe));
    Assert.Empty(Directory.GetFileSystemEntries(_work));
    return ex;
  }

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void FileDeletedAfterExtractionFailsNamingThePath(bool zip)
  {
    var ex = AssertCheckFails(zip, staging => File.Delete(Path.Combine(staging, Top, "ECS3DEditor")), null);

    Assert.Contains(Victim, ex.Message);
    Assert.Contains("disappeared after extraction", ex.Message);
    Assert.Contains("false positive", ex.Message);
    Assert.True(File.Exists(Path.Combine(ExtractWith(Archive(zip), null, null), "ECS3DEditor")));
  }

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void TruncatedFileFailsNamingThePath(bool zip)
  {
    var ex = AssertCheckFails(zip,
      staging => File.WriteAllText(Path.Combine(staging, Top, "ECS3DEditor"), "x"), null);

    Assert.Contains(Victim, ex.Message);
    Assert.Contains("expected", ex.Message);
  }

  private static readonly string[] WithEmptyFolder =
    { Top + "/", Top + "/build.json", Top + "/ECS3DEditor", Top + "/empty/" };

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void EmptyFolderRemovedAfterExtractionFails(bool zip)
  {
    var archive = zip ? MakeZip(WithEmptyFolder) : MakeTar(WithEmptyFolder);
    Assert.True(Directory.Exists(Path.Combine(ExtractWith(archive, null, null), "empty")));

    var ex = Assert.Throws<PackageVerificationException>(
      () => ExtractWith(archive, staging => Directory.Delete(Path.Combine(staging, Top, "empty")), null));

    Assert.Equal(Top + "/empty could not be read after extraction: the folder is missing", ex.Message);
  }

  [Fact]
  public void DotSlashPrefixedTarNamesPass()
  {
    var names = new[] { "./", "./" + Top + "/", "./" + Top + "/build.json", "./" + Top + "/lib/", "./" + Top + "/lib/a" };
    var probed = new List<string>();

    var root = ExtractWith(MakeTar(names), null, probed.Add);

    Assert.True(File.Exists(Path.Combine(root, "lib", "a")));
    Assert.Equal(2, probed.Count);
  }

  [Fact]
  public void ZipWithTrailingSlashFolderEntryPasses()
  {
    var root = ExtractWith(MakeZip(WithEmptyFolder), null, null);

    Assert.True(Directory.Exists(Path.Combine(root, "empty")));
  }

  [Fact]
  public void EntryOutsideStagingIsRejectedByTheCheck()
  {
    var staging = Path.Combine(_work, "s");
    Directory.CreateDirectory(staging);
    File.WriteAllText(Path.Combine(_work, "x"), "x");
    var ok = new ExtractedEntry("inside", ExtractedEntryKind.File, 1, true);
    File.WriteAllText(Path.Combine(staging, "inside"), "x");

    ExtractedFileCheck.Verify(new[] { ok }, staging, null, CancellationToken.None);
    var ex = Assert.Throws<PackageVerificationException>(() => ExtractedFileCheck.Verify(
      new[] { ok, new ExtractedEntry("../x", ExtractedEntryKind.File, 1, true) }, staging, null,
      CancellationToken.None));

    Assert.Contains("../x", ex.Message);
  }

  [Fact]
  public void TarFileWithoutOwnerReadIsNotOpenedButStillChecked()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Unix modes only exist on Unix file systems.
    }

    PaxTarEntry Entry(string name, int mode) => new(TarEntryType.RegularFile, Top + "/" + name)
    {
      DataStream = Content(name),
      Mode = (UnixFileMode)mode,
    };

    var archive = MakeTar(ValidFiles, tar =>
    {
      tar.WriteEntry(Entry("sealed", 0));
      tar.WriteEntry(Entry("open", Convert.ToInt32("644", 8)));
    });
    var probed = new List<string>();

    ExtractWith(archive, null, probed.Add);

    Assert.Contains(probed, p => p.EndsWith("open", StringComparison.Ordinal));
    Assert.DoesNotContain(probed, p => p.EndsWith("sealed", StringComparison.Ordinal));

    var ex = Assert.Throws<PackageVerificationException>(() => ExtractWith(archive,
      staging => File.Delete(Path.Combine(staging, Top, "sealed")), null));
    Assert.Contains(Top + "/sealed", ex.Message);
  }

  [Theory]
  [InlineData(0x800700E1)]
  [InlineData(0x800700E2)]
  public void WindowsSecurityBlockGetsTheSecurityMessage(uint hresult)
  {
    var probed = new List<string>();
    void Probe(string path)
    {
      probed.Add(path);
      if (path.EndsWith("ECS3DEditor", StringComparison.Ordinal))
      {
        throw new IOException("Operation did not complete successfully because the file contains a virus.",
          unchecked((int)hresult));
      }
    }

    var ex = AssertCheckFails(true, null, Probe);

    Assert.StartsWith("Windows security blocked " + Victim + ". The update was not installed.", ex.Message);
    Assert.Contains("false positive", ex.Message);
    Assert.NotNull(ex.InnerException);

    probed.Clear();
    ExtractWith(Archive(true), null, p => probed.Add(p));
    Assert.Equal(ValidFiles.Length, probed.Count);
  }

  [Fact]
  public void OtherReadFailuresGetTheGenericMessage()
  {
    var ex = AssertCheckFails(false, null, path =>
    {
      if (path.EndsWith("ECS3DEditor", StringComparison.Ordinal))
      {
        throw new IOException("disk on fire");
      }
    });

    Assert.Equal(Victim + " could not be read after extraction: disk on fire", ex.Message);
  }

  [Fact]
  public void AccessDeniedIsReportedAsUnreadable()
  {
    var ex = AssertCheckFails(true, null, _ => throw new UnauthorizedAccessException("denied"));

    Assert.Contains("could not be read after extraction: denied", ex.Message);
  }

  [Fact]
  public void FileHeldOpenExclusivelyIsReportedAsUnreadable()
  {
    if (!OperatingSystem.IsWindows())
    {
      return; // Only Windows refuses a read of a file another handle holds without sharing.
    }

    FileStream? held = null;
    try
    {
      var ex = Assert.Throws<PackageVerificationException>(() => ExtractWith(Archive(true),
        staging => held = new FileStream(Path.Combine(staging, Top, "ECS3DEditor"),
          FileMode.Open, FileAccess.ReadWrite, FileShare.None), null));

      Assert.StartsWith(Victim + " could not be read after extraction", ex.Message);
      Assert.Contains("The staging folder could not be removed: " + Staging, ex.Message);
    }
    finally
    {
      held?.Dispose();
    }
  }

  [Fact]
  public void CancellationIsHonoredDuringTheFileCheck()
  {
    using var cts = new CancellationTokenSource();
    var probed = 0;

    Assert.ThrowsAny<OperationCanceledException>(() => ExtractWith(MakeZip(ManyFiles()), null, _ =>
    {
      if (++probed == 2)
      {
        cts.Cancel();
      }
    }, cts.Token));

    Assert.Equal(2, probed);
    Assert.Empty(Directory.GetFileSystemEntries(_work));
  }

  [Fact]
  public void SymlinksAreCheckedAsLinksAndNotFollowed()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Creating symlinks needs a privilege on Windows.
    }

    string Make() => MakeTar(ValidFiles, tar =>
      tar.WriteEntry(new PaxTarEntry(TarEntryType.SymbolicLink, Top + "/dangling") { LinkName = "nowhere" }));

    var probed = new List<string>();
    var root = ExtractWith(Make(), null, probed.Add);
    Assert.Equal("nowhere", new FileInfo(Path.Combine(root, "dangling")).LinkTarget);
    Assert.DoesNotContain(probed, p => p.EndsWith("dangling", StringComparison.Ordinal));
    Assert.Equal(ValidFiles.Length, probed.Count);
  }

  [Fact]
  public void RemovedSymlinkFailsTheCheck()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Creating symlinks needs a privilege on Windows.
    }

    var archive = MakeTar(ValidFiles, tar =>
      tar.WriteEntry(new PaxTarEntry(TarEntryType.SymbolicLink, Top + "/link") { LinkName = "build.json" }));

    var ex = Assert.Throws<PackageVerificationException>(() =>
      ExtractWith(archive, staging => File.Delete(Path.Combine(staging, Top, "link")), null));

    Assert.Contains(Top + "/link", ex.Message);
  }

  [Fact]
  public void ManifestSymlinkIsNotARegularFile()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Creating symlinks needs a privilege on Windows.
    }

    var folder = Path.Combine(Staging, Top);
    Directory.CreateDirectory(folder);
    File.WriteAllText(Path.Combine(folder, "real.json"), "{}");
    File.CreateSymbolicLink(Path.Combine(folder, "build.json"), "real.json");

    Assert.Throws<PackageVerificationException>(() => PackageExtractor.FindPackageRoot(Staging, "pkg.zip"));

    File.Delete(Path.Combine(folder, "build.json"));
    File.WriteAllText(Path.Combine(folder, "build.json"), "{}");
    Assert.Equal(folder, PackageExtractor.FindPackageRoot(Staging, "pkg.zip"));
  }

  [Fact]
  public void TopFolderSymlinkIsNotARealDirectory()
  {
    if (OperatingSystem.IsWindows())
    {
      return; // Creating symlinks needs a privilege on Windows.
    }

    var real = Path.Combine(_work, "real");
    Directory.CreateDirectory(real);
    File.WriteAllText(Path.Combine(real, "build.json"), "{}");
    Directory.CreateDirectory(Staging);
    Directory.CreateSymbolicLink(Path.Combine(Staging, Top), real);

    Assert.Throws<PackageVerificationException>(() => PackageExtractor.FindPackageRoot(Staging, "pkg.zip"));
  }
}