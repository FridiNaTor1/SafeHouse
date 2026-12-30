using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void ObserveWorldRevision(NativeWorldSession session)
    {
        if (project is null || savingNativeWorld) return;
        if (!session.Dirty)
        {
            if (session.RecoveryRevision is not null)
            {
                session.RecoveryRevision = null;
                ScheduleWorldRecovery();
            }
            return;
        }
        // A dirty flag stays set across edits. Schedule exactly once per completed
        // transaction, including undo/redo while the user is in another SDK pane.
        var revision = ReadNativeIndicator(session.Link("recovery-revision.txt"));
        if (revision is null || revision == session.RecoveryRevision) return;
        session.RecoveryRevision = revision;
        ScheduleWorldRecovery();
    }

    // The editor watches a single request file. Autosave and explicit copies must
    // never replace each other's request or consume a different level's result.
    private readonly SemaphoreSlim worldSnapshotGate = new(1, 1);

    private async Task<bool> CaptureWorldRecovery(ProjectArchive recoveryCopy)
    {
        var world = nativeWorldSession;
        var generation = projectSession;
        await worldSnapshotGate.WaitAsync();
        try
        {
            if (world != nativeWorldSession || generation != projectSession) return false;
            return await CaptureWorldCheckpoint(recoveryCopy);
        }
        finally { worldSnapshotGate.Release(); }
    }

    private async Task<bool> CaptureWorldCheckpoint(ProjectArchive recoveryCopy)
    {
        if (project is not { } source || savingNativeWorld ||
            nativeWorldSession is not { Ready: true, Dirty: true } session) return false;
        if (ReferenceEquals(source, recoveryCopy))
            throw new InvalidOperationException("Native level recovery requires a detached project snapshot.");
        if (ReadNativeIndicator(session.Link("recovery-version.txt")) != "1")
            throw new InvalidOperationException(T("Werk de leveleditor bij voor automatisch herstel.",
                "Update the level editor to enable native level recovery."));

        var nonce = Guid.NewGuid().ToString("N")[..24];
        var checkpoint = session.Link("recovery-" + nonce);
        var result = checkpoint + ".result";
        WriteSceneCommandFile(session, "recovery.txt", nonce);
        await WaitForNativeWorld(session, () => File.Exists(result), TimeSpan.FromSeconds(35));
        var status = ReadNativeIndicator(result);
        try
        {
            if (status == "clean" || !StillCurrent()) return false;
            if (status != "ready") throw new InvalidDataException(status ?? "Missing level recovery result.");
            // Reuse the normal regional, source hash, size and path checks on an
            // isolated archive. The live project and its manual save files stay intact.
            await Task.Run(() =>
            {
                if (!File.Exists(Path.Combine(checkpoint, "mod.json")))
                    throw new InvalidDataException("Incomplete native level recovery snapshot.");
                SafeHouseNativeWorldProject.Capture(recoveryCopy, session.Game, session.World, checkpoint);
            }, session.Stop.Token);
            return StillCurrent();
        }
        finally
        {
            // A timeout may leave a writer in flight. Only reclaim a completed
            // checkpoint. The session owns all other scratch files until shutdown.
            try
            {
                if (status == "ready" && Directory.Exists(checkpoint) &&
                    !File.GetAttributes(checkpoint).HasFlag(FileAttributes.ReparsePoint))
                    Directory.Delete(checkpoint, recursive: true);
                File.Delete(result);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }

        bool StillCurrent() => session == nativeWorldSession && project == source &&
            !savingNativeWorld && session.Dirty && !session.Stop.IsCancellationRequested;
    }
}
