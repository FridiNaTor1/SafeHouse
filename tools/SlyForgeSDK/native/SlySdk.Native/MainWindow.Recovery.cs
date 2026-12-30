using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Threading;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record RecoveryChoice(string ProjectName, string? OriginalFile, DateTime SavedUtc, bool IsGuest, bool Conflict);
    private enum RecoveryAction { Later, Restore, SaveCopy, Discard }
    private ProjectSession? documentSession;
    private ProjectRecovery? draft;
    private string? recoveryFolder = IsSmokeTest() ? null : Path.Combine(Local, "Recovery");
    private readonly DispatcherTimer autosave = new(DispatcherPriority.Background);
    private readonly DispatcherTimer diskCheck = new(DispatcherPriority.Background);
    private FileSystemWatcher? projectWatcher;
    private string? savedRevision;
    private bool diskConflict, needsBackup, writingDraft, dirty, recoveryOpen;
    private bool worldCheckpoint;
    private long firstDirtyTick;
    private int checkVersion;
    private DateTime? lastDraftUtc;

    private bool modified
    {
        get => dirty;
        set
        {
            dirty = value;
            if (value) ClearExplorerProposal();
            if (!value) { autosave.Stop(); firstDirtyTick = 0; }
            else if (recoveryFolder != null && project != null)
            {
                if (firstDirtyTick == 0) firstDirtyTick = Environment.TickCount64;
                ScheduleDraft();
            }
        }
    }

    private void InitializeRecovery()
    {
        autosave.Tick += async (_, _) => await WriteDraft();
        InitializeExternalChanges();
        Closed += (_, _) => EndDocument(discard: true);
    }

    private void ScheduleWorldRecovery()
    {
        if (recoveryFolder == null || project == null) return;
        worldCheckpoint = true;
        if (firstDirtyTick == 0) firstDirtyTick = Environment.TickCount64;
        ScheduleDraft();
    }

    private void ScheduleDraft()
    {
        if (writingDraft || (!dirty && !worldCheckpoint) || recoveryFolder == null) return;
        autosave.Stop();
        // Debounce short edits. Sustained typing must still produce a checkpoint.
        var remaining = 15000 - (Environment.TickCount64 - firstDirtyTick);
        autosave.Interval = TimeSpan.FromMilliseconds(Math.Clamp(remaining, 1, 2000));
        autosave.Start();
    }

    private ProjectArchive CaptureProject()
    {
        var snapshot = project!.Snapshot();
        var pretty = new JsonSerializerOptions { WriteIndented = true };
        // A portable shader can travel between the native and web editors.
        // Only add desktop-only scene data when this project actually has it.
        bool shader = IsGuestProject && GuestShaders.Present(snapshot);
        if (!shader || scene.Count != 0 || snapshot.Entries.ContainsKey(ScenePath))
            snapshot.SetText(ScenePath, JsonSerializer.Serialize(scene, pretty));
        if (!shader || textureMappings.Count != 0 || snapshot.Entries.ContainsKey(TextureMapPath))
            snapshot.SetText(TextureMapPath, JsonSerializer.Serialize(textureMappings, pretty));
        snapshot.Entries.Remove(ProjectRecovery.Entry);
        return snapshot;
    }

    private async Task WriteDraft()
    {
        autosave.Stop();
        if (writingDraft || (!modified && !worldCheckpoint) || recoveryFolder == null || documentSession is not { } session) return;
        writingDraft = true;
        worldCheckpoint = false;
        firstDirtyTick = 0;
        var generation = projectSession;
        try
        {
            var owner = draft ??= ProjectRecovery.Start(recoveryFolder);
            var view = current;
            var source = sourcePath;
            var path = projectPath;
            var revision = path == null ? null : savedRevision;
            var snapshot = CaptureProject();
            bool pendingLevel = nativeWorldSession is { Ready:true, Dirty:true };
            bool level = pendingLevel && await CaptureWorldRecovery(snapshot);
            if (draft != owner) return;
            if (pendingLevel && !level)
            {
                // Capture may have populated the detached snapshot before a discard
                // or world switch. Re-read all documents on the next pass.
                ScheduleWorldRecovery();
                return;
            }
            if (!level && !modified)
            {
                if (nativeWorldSession is not { Dirty:true } && !savingNativeWorld)
                {
                    // Undo to the saved level or an explicit discard invalidated this checkpoint.
                    draft = null;
                    lastDraftUtc = null;
                    UpdateRecoveryLabels();
                    owner.Discard();
                }
                return;
            }
            await Task.Run(() =>
            {
                session.Write(snapshot, view, source);
                owner.Write(snapshot, path, revision);
            });
            if (draft == owner)
            {
                lastDraftUtc = DateTime.UtcNow;
                ClearAppliedModelDrafts(snapshot);
                UpdateRecoveryLabels();
            }
        }
        catch (Exception issue)
        {
            if (generation == projectSession && (modified || nativeWorldSession is { Dirty:true }))
            {
                LogBuild(T("Herstelkopie mislukt · ", "Recovery copy failed · ") + issue.Message, OutputLevel.Warning);
                if (firstDirtyTick == 0)
                {
                    worldCheckpoint = nativeWorldSession is { Dirty:true };
                    autosave.Interval = TimeSpan.FromSeconds(30);
                    autosave.Start();
                }
            }
        }
        finally
        {
            writingDraft = false;
            if (firstDirtyTick != 0) ScheduleDraft();
        }
    }

    private void EndDocument(bool discard)
    {
        StopExternalChecks();
        modified = false;
        worldCheckpoint = false;
        diskConflict = false;
        lastDraftUtc = null;
        if (draft != null)
        {
            try { if (discard) draft.Discard(); else draft.Dispose(); }
            catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Warning); }
            draft = null;
        }
        if (discard) ClearAppliedModelDrafts();
    }

    private void BindDocument(ProjectSession session, string? revision, bool migrate = false,
        ProjectRecovery? recovered = null)
    {
        if (recovered != null && recovered == draft) draft = null;
        EndDocument(discard:true);
        documentSession = session;
        savedRevision = revision;
        needsBackup = migrate;
        draft = recovered;
        WatchExternalChanges();
        UpdateRecoveryLabels();
    }

    private void UpdateRecoveryLabels()
    {
        RecoveryMenu.Header = T("Herstellen", "Recover");
        RecoverProjectMenu.Header = T("Niet-opgeslagen project…", "Unsaved project…");
        RecoverModelMenu.Header = T("Model uit de modelbouwer…", "Model Builder draft…");
        SaveCopyMenu.Header = T("Projectkopie opslaan…", "Save project copy…");
        SaveCopyMenu.IsEnabled = project != null;
        DiskConflictButton.Content = T("Extern gewijzigd · opties…", "Changed on disk · options…");
        DiskConflictButton.Visibility = diskConflict ? Visibility.Visible : Visibility.Collapsed;
        DraftTime.Visibility = !diskConflict && lastDraftUtc.HasValue ? Visibility.Visible : Visibility.Collapsed;
        DraftTime.Text = T("Herstelkopie ", "Recovery copy ") + lastDraftUtc?.ToLocalTime().ToString("HH:mm:ss");
        DraftTime.ToolTip = ShortcutTip("Bij een onderbreking kun je deze versie herstellen via Bestand. Ctrl+S slaat het project op.",
            "After an interruption, recover this version from File. Press Ctrl+S to save the project.");
    }

    private async void SaveProjectCopy()
    {
        try
        {
            if (project == null || ChooseCopyPath(project) is not { } copy) return;
            var name = project.Name;
            await SaveDetachedProject(copy);
            RegisterRecent(copy, name);
            Log(T("Projectkopie opgeslagen · ", "Project copy saved · ") + copy);
        }
        catch (Exception issue) { AppendOutput(issue.Message, OutputLevel.Error, false); }
    }

    private async Task SaveDetachedProject(string copy)
    {
        var snapshot = CaptureProject();
        var session = documentSession ?? ProjectSession.Read(snapshot);
        var view = current;
        var source = sourcePath;
        if (savingNativeWorld || (nativeWorldSession is { Dirty: true } && !await CaptureWorldRecovery(snapshot)))
            throw new IOException(T("Het level is intussen gewijzigd. Bewaar de kopie opnieuw.",
                "The level changed during capture. Save a copy again."));
        await Task.Run(() =>
        {
            session.Write(snapshot, view, source);
            WriteCopy(snapshot, copy);
        });
    }

    private string? ChooseCopyPath(ProjectArchive snapshot)
    {
        var folder = new OpenFolderDialog { Title = T("Kies waar de nieuwe projectmap komt", "Choose where to create the new project folder") };
        if (folder.ShowDialog(this) != true) return null;
        var name = SafeName(snapshot.Name).Trim(' ','.');
        if (string.IsNullOrEmpty(name) || name.Length > 90) name = "SlyForge";
        name += T("-kopie", "-copy");
        for (var n = 1; n <= 999; n++)
        {
            var leaf = n == 1 ? name : name + "-" + n;
            var target = Path.Combine(folder.FolderName, leaf);
            if (!Directory.Exists(target) && !File.Exists(target))
                return Path.Combine(target, leaf + ".slyn");
        }
        throw new IOException(T("Kies een andere map.", "Choose another folder."));
    }

    private static void WriteCopy(ProjectArchive original, string file)
    {
        if (GuestWorkspace.IsGuest(original)) { GuestWorkspace.CreateRecovered(original, file); return; }
        ProjectDisk.CheckDestination(file);
        var snapshot = original.Snapshot();
        var before = ProjectSession.Read(snapshot);
        snapshot.Entries.Remove("editor/session.json");
        snapshot.Entries.Remove(ProjectRecovery.Entry);
        if (snapshot.Manifest.ContainsKey("projectGuid")) snapshot.Manifest["projectGuid"] = Guid.NewGuid().ToString("D");
        ProjectSession.Read(snapshot).Write(snapshot, before.Workspace, before.ActiveDocument);
        if (Directory.Exists(Path.GetDirectoryName(file))) throw new IOException("Choose a new folder.");
        snapshot.SaveChecked(file, null);
    }

    private static bool SameProject(string? left, string? right) =>
        string.Equals(left, right, StringComparison.OrdinalIgnoreCase);

    private bool RestoreDraft(ProjectRecovery owner, ProjectRecovery.Snapshot backup)
    {
        var original = backup.Info.OriginalFile;
        // A restored document is editable. Keep the recovered checkpoint independent.
        var snapshot = backup.Archive.Snapshot();
        var session = ProjectSession.Read(snapshot);
        var disk = original == null ? null : ProjectDisk.Open(original);
        if (disk?.Revision != backup.Info.Revision ||
            (disk?.Guest != null) != GuestWorkspace.IsGuest(snapshot) ||
            disk != null && (!disk.Session.NeedsMigration || disk.Guest != null) && disk.Session.ProjectId != session.ProjectId)
            throw new IOException(T("Het origineel is veranderd. Bewaar een kopie.", "The original changed. Save a copy."));
        if (!LeavePlatformMode()) return false;
        ActivateProject(snapshot, original, session, disk?.Guest, disk?.Revision,
            disk?.Session.NeedsMigration == true, owner);
        return true;
    }

    private bool OfferRecovery(string? requested, bool automatic)
    {
        if (recoveryFolder == null || recoveryOpen) return false;
        recoveryOpen = true;
        try
        {
            bool found = false;
            foreach (var owner in ProjectRecovery.Pending(recoveryFolder))
            {
                try
                {
                    var backup = owner.Read();
                    var info = backup.Info;
                    if (requested != null && !SameProject(info.OriginalFile, requested)) continue;
                    bool guest = GuestWorkspace.IsGuest(backup.Archive);
                    bool conflict = info.OriginalFile == null ? guest :
                        !ProjectDisk.Matches(info.OriginalFile, info.Revision!, guest);
                    found = true;
                    var choice = new RecoveryChoice(backup.Archive.Name, info.OriginalFile, info.SavedUtc, guest, conflict);
                    switch (ShowRecoveryDialog(choice))
                    {
                        case RecoveryAction.Restore when !conflict:
                            if (!ConfirmClose()) return false;
                            return RestoreDraft(owner, backup);
                        case RecoveryAction.SaveCopy:
                            if (ChooseCopyPath(backup.Archive) is not { } target) return false;
                            WriteCopy(backup.Archive, target);
                            RegisterRecent(target, backup.Archive.Name);
                            if (!ConfirmClose()) return false;
                            Open(target);
                            owner.Discard();
                            return true;
                        case RecoveryAction.Discard:
                            owner.Discard();
                            break;
                        case RecoveryAction.Later:
                            if (automatic) return false;
                            break;
                    }
                }
                catch (Exception issue)
                {
                    LogBuild(T("Herstelkopie behouden · ", "Recovery copy kept · ") + issue.Message, OutputLevel.Warning);
                }
                finally { if (draft != owner) owner.Dispose(); }
            }
            if (!automatic && !found)
                MessageBox.Show(this, T("Geen afgesloten sessies met herstelbare wijzigingen gevonden.",
                    "No closed sessions with recoverable changes were found."), "SlyForge");
            return false;
        }
        finally { recoveryOpen = false; }
    }

    private void OpenAtStartup(string? requested)
    {
        if (requested != null) requested = Path.GetFullPath(requested);
        bool restored = false;
        Try(() => restored = OfferRecovery(requested, automatic:true));
        if (!restored && requested != null) Open(requested);
        if (!restored && requested == null) OfferModelRecovery();
    }

    private void SaveDocument(string file, ProjectArchive snapshot, ProjectSession next, string? approvedReplacement)
    {
        if (!IsGuestProject) ProjectDisk.CheckDestination(file);
        bool existing = SameProject(file, projectPath);
        var expected = existing ? savedRevision : approvedReplacement;
        if (expected != null && !ProjectDisk.Matches(file, expected, IsGuestProject))
        {
            diskConflict = true;
            UpdateRecoveryLabels();
            throw new IOException(T("Project extern gewijzigd. Bewaar een kopie of open het project opnieuw.",
                "Project changed on disk. Save a copy or reopen it."));
        }
        if (needsBackup && expected != null)
        {
            if (!ApproveMigration(file)) throw new OperationCanceledException(T("Bijwerken geannuleerd.", "Project update cancelled."));
            var backup = ProjectDisk.Backup(file, expected, IsGuestProject);
            Log(T("Reservekopie vóór migratie · ", "Backup before migration · ") + backup);
        }
        string revision;
        if (IsGuestProject)
        {
            if (guestWorkspace == null) throw new InvalidOperationException("Reopen the C++ project.");
            guestWorkspace.Save(snapshot, file);
            revision = guestWorkspace.Revision();
            ++guestRevision;
            ClearExplorerProposal();
        }
        else revision = snapshot.SaveChecked(file, expected);
        foreach (var entry in new[] { ScenePath, TextureMapPath })
            if (snapshot.Entries.TryGetValue(entry, out var saved)) project!.Entries[entry] = saved;
        project!.Entries["editor/session.json"] = snapshot.Entries["editor/session.json"];
        projectPath = file;
        BindDocument(next, revision);
    }
}
