using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool watchingProject, checkingDisk, watchWarning;
    private int busyChecks;

    private void InitializeExternalChanges()
    {
        Activated += (_, _) => QueueExternalCheck();
        diskCheck.Tick += async (_, _) => await CheckExternalChanges();
    }

    private void StopExternalChecks()
    {
        ++checkVersion;
        watchingProject = false;
        diskCheck.Stop();
        projectWatcher?.Dispose();
        projectWatcher = null;
        watchWarning = false;
        busyChecks = 0;
    }

    // One background read at a time. Bursts of events should neither starve the
    // next read nor postpone a change behind a slow retry for an unavailable file.
    private void QueueExternalCheck(int delay = 350)
    {
        if (!watchingProject) return;
        if (diskCheck.IsEnabled && diskCheck.Interval.TotalMilliseconds <= delay) return;
        diskCheck.Stop();
        diskCheck.Interval = TimeSpan.FromMilliseconds(delay);
        diskCheck.Start();
    }

    private void WatchExternalChanges()
    {
        if (projectPath is not { } path || savedRevision == null || recoveryFolder == null) return;
        watchingProject = true;
        var generation = checkVersion;
        try
        {
            var watcher = ProjectDisk.Watch(path, IsGuestProject, () => Dispatcher.InvokeAsync(() =>
            {
                if (generation == checkVersion) QueueExternalCheck();
            }));
            watcher.Error += (_, _) => Dispatcher.InvokeAsync(() => ExternalWatcherFailed(watcher));
            projectWatcher = watcher;
            watchWarning = false;
        }
        catch (Exception issue)
        {
            if (!watchWarning)
                LogBuild(T("Bestandsbewaking onderbroken. SlyForge controleert het project regelmatig. ",
                    "File notifications unavailable. SlyForge will check the project periodically. ") + issue.Message,
                    OutputLevel.Warning);
            watchWarning = true;
        }
        // Include changes made between the initial read and enabling notifications.
        QueueExternalCheck(projectWatcher == null ? 4000 : 350);
    }

    private void ExternalWatcherFailed(FileSystemWatcher failed)
    {
        if (failed != projectWatcher) return;
        projectWatcher = null;
        failed.Dispose();
        QueueExternalCheck();
    }

    private static bool? DiskChanged(string path, string revision, bool guest)
    {
        try { return (guest ? ProjectDisk.Open(path).Revision : ProjectArchive.FileHash(path)) != revision; }
        // Sharing and lock violations may not generate a notification on release.
        catch (IOException issue) when ((issue.HResult & 0xFFFF) is 32 or 33) { return null; }
        catch (Exception) { return true; } // Missing or invalid files still need an explicit decision.
    }

    private async Task CheckExternalChanges()
    {
        diskCheck.Stop();
        if (!watchingProject || projectPath is not { } path || savedRevision is not { } revision) return;
        if (checkingDisk) { QueueExternalCheck(); return; }
        if (projectWatcher is { EnableRaisingEvents: false } stopped) ExternalWatcherFailed(stopped);
        if (projectWatcher == null) WatchExternalChanges();
        var generation = checkVersion;
        bool guest = IsGuestProject;
        bool? changed;
        checkingDisk = true;
        try { changed = await Task.Run(() => DiskChanged(path, revision, guest)); }
        finally { checkingDisk = false; }
        if (generation != checkVersion) return;
        if (changed == null)
        {
            if (++busyChecks == 3)
                LogBuild(T("Een projectbestand is in gebruik. SlyForge probeert het opnieuw.",
                    "A project file is busy. SlyForge will check again."), OutputLevel.Warning);
            QueueExternalCheck(busyChecks < 3 ? 700 : 4000);
            return;
        }
        busyChecks = 0;
        if (changed.Value == diskConflict) return;
        diskConflict = changed.Value;
        if (diskConflict) ClearExplorerProposal();
        UpdateRecoveryLabels();
        if (diskConflict) Log(T("Project extern gewijzigd. Bewaar een kopie of open het project opnieuw.",
            "Project changed on disk. Save a copy or reopen the project."));
    }

    private void ResolveDiskChange()
    {
        if (projectPath is not { } path || project == null || recoveryFolder == null) return;
        var generation = checkVersion;
        var answer = AskAboutProject(T("Project extern gewijzigd", "Project changed on disk"),
            T("Bewaar je werk in een nieuwe map of open de versie op schijf. Bij heropenen vraagt SlyForge wat je met je wijzigingen wilt doen.",
                "Save your work in a new folder or reopen the files on disk. If you have unsaved edits, SlyForge asks what to do with them first."),
            path, FileDecision.Copy, FileDecision.Reopen);
        if (generation != checkVersion) return;
        if (answer == FileDecision.Copy) { SaveProjectCopy(); return; }
        if (answer == FileDecision.Reopen) _ = ReopenChangedProject(path, generation, recoveryFolder);
    }

    private async Task ReopenChangedProject(string path, int generation, string recoveryRoot)
    {
        var worldAtPrompt = nativeWorldSession;
        try
        {
            // Validate the detached candidate before asking to discard any work.
            var disk = ProjectDisk.Open(path);
            ReadProjectScene(disk.Archive);
            ReadWorldEdits(disk.Archive);
            var mappings = disk.Archive.ReadText(TextureMapPath);
            if (!string.IsNullOrWhiteSpace(mappings)) JsonSerializer.Deserialize<Dictionary<string, string>>(mappings);

            if (!CanCloseNativeWorld() || !LeavePlatformMode() || generation != checkVersion) return;
            if (modified)
            {
                var confirm = AskAboutProject(T("Lokale wijzigingen verwerpen?", "Discard local changes?"),
                    T("Verwerpen vervangt je lokale wijzigingen door de versie op schijf. Met een kopie bewaar je je werk in een nieuwe map en blijf je hier.",
                        "Discard replaces your local changes with the files on disk. Save a copy keeps your work in a new folder and leaves this project open."),
                    path, FileDecision.Copy, FileDecision.Discard);
                if (generation != checkVersion) return;
                if (confirm == FileDecision.Copy) { SaveProjectCopy(); return; }
                if (confirm != FileDecision.Discard) return;
            }

            // Keep a separate lease until the new editor tabs have opened. BindDocument
            // consumes the previous autosave and may run before activation completes.
            using var rescue = modified || nativeWorldSession is { Dirty: true }
                ? ProjectRecovery.Start(recoveryRoot) : null;
            if (rescue != null)
            {
                var snapshot = CaptureProject();
                if (nativeWorldSession is { Dirty: true } world)
                {
                    var before = snapshot.Snapshot();
                    var transaction = world.RecoveryRevision;
                    if (!await CaptureWorldRecovery(snapshot) || generation != checkVersion ||
                        transaction != world.RecoveryRevision || !SameWorkingCopy(before, CaptureProject()))
                        throw new IOException(T("Het project is intussen gewijzigd. Probeer het opnieuw.",
                            "The project changed during capture. Please try again."));
                }
                documentSession!.Write(snapshot, current, sourcePath);
                rescue.Write(snapshot, path, savedRevision);
            }
            if (savingNativeWorld || !ProjectDisk.Matches(path, disk.Revision, disk.Guest != null))
            {
                rescue?.Discard();
                throw new IOException(T("Het project is intussen gewijzigd. Controleer de bestanden en probeer opnieuw.",
                    "The project changed again. Check the files and try again."));
            }
            try
            {
                if (LiveWorldVisible) ShowWorldTab(map: true);
                StopNativeWorld();
                ActivateProject(disk.Archive, disk.PathName, disk.Session, disk.Guest, disk.Revision, disk.Session.NeedsMigration, null);
            }
            catch
            {
                if (rescue != null)
                    LogBuild(T("Je lokale werk is bewaard. Kies Bestand → Herstellen → Niet-opgeslagen project.",
                        "Your local work was kept. Use File → Recover → Unsaved project."), OutputLevel.Warning);
                throw;
            }
            rescue?.Discard();
        }
        catch (Exception issue)
        {
            Log(T("Opnieuw openen mislukt. ", "Could not reopen the project. ") + issue.Message, true);
            QueueExternalCheck();
        }
        finally
        {
            // Cancelling or failing a later step must not discard this viewport on detach.
            if (worldAtPrompt != null && worldAtPrompt == nativeWorldSession) worldAtPrompt.DiscardOnClose = false;
        }
    }

    private static bool SameWorkingCopy(ProjectArchive before, ProjectArchive after) =>
        System.Text.Json.Nodes.JsonNode.DeepEquals(before.Manifest, after.Manifest) &&
        before.Entries.Count == after.Entries.Count &&
        before.Entries.All(entry => after.Entries.TryGetValue(entry.Key, out var bytes) &&
            (bytes == entry.Value || bytes.AsSpan().SequenceEqual(entry.Value)));
}
