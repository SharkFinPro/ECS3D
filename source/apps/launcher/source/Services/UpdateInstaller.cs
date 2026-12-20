using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;

namespace ECS3DLauncher.Services;

// Swaps a staged package into the install folder by renames only, journaled so an interrupted swap is undone.
// The old files go to previous.next first and replace previous only once the swap has succeeded, so a failed
// update never costs the saved rollback version.
public sealed class UpdateInstaller
{
    private const int Attempts = 5;
    private const string BuildFile = "build.json";
    private const string DiscardPrefix = "discard-";
    private static readonly TimeSpan RetryDelay = TimeSpan.FromMilliseconds(200);

    private readonly UpdateLayout _layout;
    private readonly ILauncherLog _log;
    private readonly IUpdateMover _mover;
    private readonly Action<TimeSpan> _sleep;

    public UpdateInstaller(UpdateLayout layout, ILauncherLog log)
        : this(layout, log, new FileSystemUpdateMover(), Thread.Sleep)
    {
    }

    public UpdateInstaller(UpdateLayout layout, ILauncherLog log, IUpdateMover mover, Action<TimeSpan> sleep)
    {
        _layout = layout;
        _log = log;
        _mover = mover;
        _sleep = sleep;
    }

    public bool HasPrevious => PreviousPackageDirectory is not null;

    // The kept version's folder; a finished swap whose final rename failed still holds it in previous.next.
    public string? PreviousPackageDirectory =>
        IsPackage(NextDirectory) ? NextDirectory : IsPackage(_layout.PreviousDirectory) ? _layout.PreviousDirectory : null;

    private string NextDirectory => Path.Combine(_layout.UpdateRoot, "previous.next");

    private string RolledBackDirectory => Path.Combine(_layout.UpdateRoot, "rolledback");

    private string TempJournalFile => _layout.JournalFile + ".tmp";

    public void Install(string stagedPackageDirectory)
    {
        using FileStream guard = AcquireLock();
        ThrowIfUnfinished();
        string staged = ValidateStaged(stagedPackageDirectory);
        PromoteNext();
        Swap(staged, NextDirectory);
        try
        {
            PromoteNext();
        }
        catch (UpdateInstallException ex)
        {
            _log.Warn($"The update is installed, but the earlier version could not be filed away yet: {ex.Message}");
        }
    }

    public void RollBack()
    {
        using FileStream guard = AcquireLock();
        ThrowIfUnfinished();
        if (!HasPrevious)
        {
            throw new UpdateInstallException("There is no earlier version to go back to.");
        }

        PromoteNext();
        ClearDirectory(RolledBackDirectory);
        Swap(_layout.PreviousDirectory, RolledBackDirectory);
        TryDelete(RolledBackDirectory);
    }

    // Undoes an interrupted swap. Returns false when none was in flight.
    public bool Recover()
    {
        if (!File.Exists(_layout.JournalFile))
        {
            return false;
        }

        using FileStream? guard = TryLock();
        if (guard is null)
        {
            _log.Warn("Another launcher is updating, so an unfinished update was not undone yet.");
            return false;
        }

        UpdateJournal? journal = UpdateJournal.TryParse(ReadJournalText(), _layout.UpdateRoot, _layout.Os);
        if (journal is null)
        {
            SetJournalAside();
            return false;
        }

        _log.Warn($"Undoing an unfinished update (it stopped while moving files {journal.Phase}).");
        try
        {
            Undo(journal);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new UpdateInstallException("The earlier update could not be undone: " + ex.Message, ex);
        }

        return true;
    }

    public void CleanUp()
    {
        if (!Directory.Exists(_layout.UpdateRoot))
        {
            return;
        }

        using FileStream? guard = TryLock();
        if (guard is null || IsUnfinished)
        {
            _log.Warn("Left the update folders alone because another launcher or an unfinished update is using them.");
            return;
        }

        var targets = new List<string> { _layout.DownloadDirectory, _layout.StagingDirectory, RolledBackDirectory };
        try
        {
            if (Directory.Exists(_layout.UpdateRoot))
            {
                targets.AddRange(Directory.EnumerateDirectories(_layout.UpdateRoot, DiscardPrefix + "*"));
            }

            File.Delete(TempJournalFile);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _log.Warn($"Could not tidy the update folder: {ex.Message}");
        }

        foreach (string target in targets)
        {
            TryDelete(target);
        }

        // An update files the old version away while that version's launcher is still running, which Windows refuses.
        try
        {
            PromoteNext();
        }
        catch (UpdateInstallException ex)
        {
            _log.Warn($"The earlier version is still waiting to be filed away: {ex.Message}");
        }
    }

    private static bool IsPackage(string directory) => File.Exists(Path.Combine(directory, BuildFile));

    private bool IsUnfinished => File.Exists(_layout.JournalFile) || HasSetAsideJournal();

    private bool HasSetAsideJournal() =>
        Directory.Exists(_layout.UpdateRoot)
        && Directory.EnumerateFiles(_layout.UpdateRoot, "swap.json.corrupt-*").Any();

    // A set-aside journal means a swap may be half done, so nothing may touch the folders until a person looks.
    private void ThrowIfUnfinished()
    {
        if (File.Exists(_layout.JournalFile))
        {
            throw new UpdateInstallException("An earlier update is unfinished. Restart the launcher to undo it.");
        }

        if (HasSetAsideJournal())
        {
            throw new UpdateInstallException(
                "An earlier update was interrupted and could not be undone automatically. Reinstall ECS3D, or delete the .update folder inside the install folder, to update again.");
        }
    }

    private FileStream AcquireLock() =>
        TryLock() ?? throw new UpdateInstallException("Another launcher is updating. Try again once it has finished.");

    private FileStream? TryLock()
    {
        try
        {
            Directory.CreateDirectory(_layout.UpdateRoot);
            return new FileStream(
                Path.Combine(_layout.UpdateRoot, "update.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private string ValidateStaged(string stagedPackageDirectory)
    {
        string staged = Path.GetFullPath(stagedPackageDirectory);
        if (!Directory.Exists(staged) || !IsPackage(staged))
        {
            throw new UpdateInstallException("The downloaded update is incomplete, so it was not installed.");
        }

        bool inside = UpdatePaths.IsInside(_layout.UpdateRoot, staged, _layout.Os)
            && !UpdatePaths.IsInside(_layout.PreviousDirectory, staged, _layout.Os)
            && !UpdatePaths.IsInside(NextDirectory, staged, _layout.Os);
        if (!inside)
        {
            throw new UpdateInstallException("The downloaded update is not in the update folder, so it was not installed.");
        }

        return staged;
    }

    // Files a finished swap's displaced copy as the saved previous version, replacing the older one.
    private void PromoteNext()
    {
        if (!Directory.Exists(NextDirectory))
        {
            return;
        }

        if (!IsPackage(NextDirectory))
        {
            ClearDirectory(NextDirectory);
            return;
        }

        ClearDirectory(_layout.PreviousDirectory);
        try
        {
            MoveWithRetry(NextDirectory, _layout.PreviousDirectory);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new UpdateInstallException("The saved earlier version could not be put in place: " + ex.Message, ex);
        }
    }

    private void Swap(string source, string displaced)
    {
        var journal = new UpdateJournal(UpdateJournal.OutPhase, source, displaced);
        try
        {
            Retry(() => Directory.CreateDirectory(displaced));
            WriteJournal(journal);
            MoveEntries(_layout.InstallDirectory, displaced, launcherFirst: false);
            journal = journal with { Phase = UpdateJournal.InPhase };
            WriteJournal(journal);
            MoveEntries(source, _layout.InstallDirectory, launcherFirst: true);
            DeleteJournal();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw Restore(journal, ex);
        }

        TryDeleteEmpty(source);
    }

    private UpdateInstallException Restore(UpdateJournal journal, Exception cause)
    {
        try
        {
            Undo(journal);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _log.Error($"Restoring the install folder failed: {ex.Message}");
            return new UpdateInstallException(
                "The update could not be completed and is left incomplete. It will be undone the next time the launcher starts.",
                cause);
        }

        return new UpdateInstallException(
            "The update could not be installed, so the previous version was restored: " + cause.Message, cause);
    }

    private void Undo(UpdateJournal journal)
    {
        if (journal.Phase == UpdateJournal.InPhase)
        {
            Retry(() => Directory.CreateDirectory(journal.Source));
            MoveEntries(_layout.InstallDirectory, journal.Source, launcherFirst: false);
            _log.Warn("Moved the new files out of the install folder.");
            WriteJournal(journal with { Phase = UpdateJournal.OutPhase });
        }

        if (Directory.Exists(journal.Displaced))
        {
            MoveEntries(journal.Displaced, _layout.InstallDirectory, launcherFirst: true);
            _log.Warn("Moved the previous files back into the install folder.");
            TryDeleteEmpty(journal.Displaced);
        }

        DeleteJournal();
    }

    private string ReadJournalText()
    {
        try
        {
            return Retry(() => File.ReadAllText(_layout.JournalFile));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new UpdateInstallException("The unfinished update could not be read yet: " + ex.Message, ex);
        }
    }

    private void SetJournalAside()
    {
        string aside = _layout.JournalFile + ".corrupt-" + Guid.NewGuid().ToString("N");
        _log.Warn("The update journal is unreadable and was set aside; nothing was undone.");
        try
        {
            File.Move(_layout.JournalFile, aside);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _log.Warn($"Could not set the update journal aside: {ex.Message}");
        }
    }

    // The temp file is flushed before the rename so a crash never leaves a half-written journal.
    private void WriteJournal(UpdateJournal journal) =>
        Retry(() =>
        {
            using (var stream = new FileStream(TempJournalFile, FileMode.Create, FileAccess.Write, FileShare.None))
            {
                stream.Write(Encoding.UTF8.GetBytes(journal.ToJson(_layout.UpdateRoot)));
                stream.Flush(flushToDisk: true);
            }

            File.Move(TempJournalFile, _layout.JournalFile, overwrite: true);
            return true;
        });

    private void DeleteJournal() =>
        Retry(() =>
        {
            File.Delete(_layout.JournalFile);
            return true;
        });
    // The launcher file moves last on the way out and first on the way in, so a half-finished swap
    // never leaves an old launcher beside new files for long.
    private void MoveEntries(string from, string to, bool launcherFirst)
    {
        bool isInstall = string.Equals(from, _layout.InstallDirectory, StringComparison.Ordinal);
        List<string> ordered = Directory.EnumerateFileSystemEntries(from)
            .Select(entry => Path.GetFileName(entry)!)
            .Where(name => !(isInstall && IsUpdateRoot(name)))
            .OrderBy(name => IsLauncher(name) == launcherFirst ? 0 : 1)
            .ToList();
        foreach (string name in ordered)
        {
            MoveWithRetry(Path.Combine(from, name), Path.Combine(to, name));
        }
    }

    private bool IsUpdateRoot(string name) =>
        string.Equals(name, UpdateLayout.FolderName, UpdatePaths.ComparisonFor(_layout.Os));

    private bool IsLauncher(string name) =>
        string.Equals(name, _layout.LauncherFileName, UpdatePaths.ComparisonFor(_layout.Os));

    private void MoveWithRetry(string source, string destination) =>
        Retry(() =>
        {
            _mover.Move(source, destination);
            return true;
        });

    // Antivirus and indexers hold new files briefly, so a busy file is tried again after a short sleep.
    private T Retry<T>(Func<T> action)
    {
        int attempt = 1;
        while (true)
        {
            try
            {
                return action();
            }
            catch (Exception ex) when (attempt < Attempts && ex is IOException or UnauthorizedAccessException)
            {
                _sleep(RetryDelay);
                attempt++;
            }
        }
    }

    // A running old launcher cannot be deleted but can be renamed, so what is left moves into a discard folder.
    private void ClearDirectory(string path)
    {
        if (!Directory.Exists(path))
        {
            return;
        }

        try
        {
            Directory.Delete(path, recursive: true);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            MoveToDiscard(path);
        }
    }

    private void MoveToDiscard(string path)
    {
        string aside = Path.Combine(_layout.UpdateRoot, DiscardPrefix + Guid.NewGuid().ToString("N"));
        try
        {
            Retry(() => Directory.CreateDirectory(aside));
            MoveEntries(path, aside, launcherFirst: false);
            Directory.Delete(path);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new UpdateInstallException("The saved earlier version could not be cleared: " + ex.Message, ex);
        }
    }

    private void TryDelete(string path)
    {
        try
        {
            if (Directory.Exists(path))
            {
                Directory.Delete(path, recursive: true);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _log.Warn($"Could not delete {path}: {ex.Message}");
        }
    }

    private void TryDeleteEmpty(string path)
    {
        try
        {
            if (Directory.Exists(path) && !Directory.EnumerateFileSystemEntries(path).Any())
            {
                Directory.Delete(path);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _log.Warn($"Could not delete {path}: {ex.Message}");
        }
    }
}