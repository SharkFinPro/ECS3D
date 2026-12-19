using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;

namespace ECS3DLauncher.Services;

public sealed record ProcessEntry(int Id, string Name, string? ExecutablePath);

public interface IProcessList
{
    IReadOnlyList<ProcessEntry> Snapshot();
}

public sealed class SystemProcessList : IProcessList
{
    public IReadOnlyList<ProcessEntry> Snapshot()
    {
        var found = new List<Process>();
        try
        {
            foreach (EngineExecutable executable in Enum.GetValues<EngineExecutable>())
            {
                found.AddRange(Process.GetProcessesByName(EngineExecutableNames.BaseName(executable)));
            }

            return found.Select(Describe).OfType<ProcessEntry>().ToList();
        }
        finally
        {
            foreach (Process process in found)
            {
                process.Dispose();
            }
        }
    }

    // A process that has already exited cannot block an update, so it is left out.
    private static ProcessEntry? Describe(Process process)
    {
        try
        {
            return new ProcessEntry(process.Id, process.ProcessName, PathOf(process));
        }
        catch (InvalidOperationException)
        {
            return null;
        }
    }

    private static string? PathOf(Process process)
    {
        try
        {
            return process.MainModule?.FileName;
        }
        catch (Exception ex) when (ex is Win32Exception or InvalidOperationException or NotSupportedException)
        {
            return null;
        }
    }
}

public sealed record EngineProcessCounts(int Editors, int Clients, int Servers)
{
    public int Total => Editors + Clients + Servers;

    public static EngineProcessCounts Count(IReadOnlyList<ProcessEntry> entries) => new(
        entries.Count(entry => Is(entry, EngineExecutable.Editor)),
        entries.Count(entry => Is(entry, EngineExecutable.Client)),
        entries.Count(entry => Is(entry, EngineExecutable.Server)));

    private static bool Is(ProcessEntry entry, EngineExecutable executable) =>
        string.Equals(entry.Name, EngineExecutableNames.BaseName(executable), StringComparison.OrdinalIgnoreCase);
}

public static class EngineProcessScan
{
    // A process whose path cannot be read may be ours, so it counts as running from the install folder.
    public static IReadOnlyList<ProcessEntry> RunningFrom(IProcessList processes, string installDirectory, HostOs os)
    {
        StringComparison comparison = os == HostOs.Linux ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase;
        string root = Canonical(installDirectory);
        string prefix = Path.EndsInDirectorySeparator(root) ? root : root + Path.DirectorySeparatorChar;
        return processes.Snapshot()
            .Where(entry => entry.ExecutablePath is null || Canonical(entry.ExecutablePath).StartsWith(prefix, comparison))
            .ToList();
    }

    private const int MaxLinkDepth = 40;

    // Symlinks are resolved so a launcher started through a link still matches the folder it really lives in.
    private static string Canonical(string path)
    {
        string full = Path.GetFullPath(path);
        try
        {
            return Canonical(full, MaxLinkDepth);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return full;
        }
    }

    // A link's target can itself pass through links (macOS /var -> /private/var), so a resolved target is walked again.
    private static string Canonical(string full, int depth)
    {
        string root = Path.GetPathRoot(full) ?? string.Empty;
        string current = root;
        foreach (string part in full[root.Length..].Split(Path.DirectorySeparatorChar, StringSplitOptions.RemoveEmptyEntries))
        {
            string next = Path.Combine(current, part);
            string resolved = ResolveLink(next);
            current = resolved == next || depth == 0 ? resolved : Canonical(Path.GetFullPath(resolved), depth - 1);
        }

        return current;
    }

    private static string ResolveLink(string path)
    {
        FileSystemInfo? info = Directory.Exists(path) ? new DirectoryInfo(path) : File.Exists(path) ? new FileInfo(path) : null;
        return info?.LinkTarget is null ? path : info.ResolveLinkTarget(returnFinalTarget: true)?.FullName ?? path;
    }
}