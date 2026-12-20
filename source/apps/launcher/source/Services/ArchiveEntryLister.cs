using System;
using System.Collections.Generic;
using System.Formats.Tar;
using System.IO;
using System.IO.Compression;
using System.Threading;

namespace ECS3DLauncher.Services;

internal static class ArchiveEntryLister
{
    public static List<ExtractedEntry> ListZip(string archivePath, CancellationToken cancellationToken)
    {
        var list = new List<ExtractedEntry>();
        using var archive = ZipFile.OpenRead(archivePath);
        foreach (var entry in archive.Entries)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var isDirectory = entry.FullName.EndsWith('/') || entry.FullName.EndsWith('\\');
            list.Add(new ExtractedEntry(Normalize(entry.FullName),
                isDirectory ? ExtractedEntryKind.Directory : ExtractedEntryKind.File, entry.Length));
        }

        return list;
    }

    public static List<ExtractedEntry> ListTar(string archivePath, CancellationToken cancellationToken)
    {
        var list = new List<ExtractedEntry>();
        using var file = File.OpenRead(archivePath);
        using var gzip = new GZipStream(file, CompressionMode.Decompress);
        using var reader = new TarReader(gzip);
        while (reader.GetNextEntry(copyData: false) is { } entry)
        {
            cancellationToken.ThrowIfCancellationRequested();
            if (KindOf(entry.EntryType) is { } kind)
            {
                list.Add(new ExtractedEntry(Normalize(entry.Name), kind, entry.Length));
            }
        }

        return list;
    }

    private static ExtractedEntryKind? KindOf(TarEntryType type) => type switch
    {
        TarEntryType.RegularFile or TarEntryType.V7RegularFile or TarEntryType.ContiguousFile
            => ExtractedEntryKind.File,
        TarEntryType.Directory => ExtractedEntryKind.Directory,
        TarEntryType.SymbolicLink or TarEntryType.HardLink => ExtractedEntryKind.Link,
        _ => null,
    };

    private static string Normalize(string name)
    {
        var trimmed = name.TrimEnd('/', '\\');
        return trimmed.StartsWith("./", StringComparison.Ordinal) ? trimmed[2..] : trimmed;
    }
}
