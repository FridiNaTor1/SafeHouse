using System.IO;
using System.Security.Cryptography;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeWorldRecovery(string output)
    {
        Run("language-en");
        var game = installedGames.Single(item => item.Region == "Europe") with { RuntimePath = null };
        installedGames = [game];
        UseInstallation(game);
        StartProject("Outback Recovery", "SlyForge", demo: false, includeSourceExamples: false);
        var original = project!;
        original.UpdateMetadata(original.Name, original.Author, "1.0.0", "Level recovery regression", null, "world");
        var baseline = Path.Combine(output, "before.slyn");
        CaptureProject().Save(baseline);
        var originalHash = ProjectArchive.FileHash(baseline);
        modified = false;
        recoveryFolder = Path.Combine(output, "drafts");
        var cave = game.Worlds.Single(item => item.Code == "o_cave_a");
        const string part = "Worlds/o_cave_a/World/166 o_cave_a/Objects.bin";
        var installedPart = Path.Combine(game.DataDirectory, part);
        var installedHash = ProjectArchive.FileHash(installedPart);
        var image = Path.Combine(output, "unsaved.png");
        Run("worlds");
        OpenWorldSelection(cave, $"select:33726;dup;opt:160=252,240,200;opt:161=45;shot:{image}");
        var session = nativeWorldSession!;
        await WaitForNativeWorld(session, () => session.Ready && session.Dirty && File.Exists(image), TimeSpan.FromSeconds(110));
        await WaitForNativeWorld(session, () => lastDraftUtc != null && !writingDraft, TimeSpan.FromSeconds(35));
        var firstTime = lastDraftUtc;
        var first = draft!.Read();
        var firstPart = SafeHouseNativeWorldProject.Read(first.Archive, game, cave).Single().Parts[part];
        if (firstPart.Length <= new FileInfo(installedPart).Length)
            throw new InvalidOperationException("The level checkpoint did not include the duplicated light.");
        CheckUntouched();
        await Task.Delay(TimeSpan.FromSeconds(3));
        if (writingDraft || lastDraftUtc != firstTime)
            throw new InvalidOperationException("An idle dirty level generated another checkpoint.");

        if (!TryNativeHistory("undo")) throw new InvalidOperationException("The editor could not undo the light edit.");
        await WaitForNativeWorld(session, () => lastDraftUtc > firstTime && !writingDraft, TimeSpan.FromSeconds(35));
        var second = draft.Read();
        var secondPart = SafeHouseNativeWorldProject.Read(second.Archive, game, cave).Single().Parts[part];
        if (firstPart.AsSpan().SequenceEqual(secondPart)) throw new InvalidOperationException("Undo did not update the recovery snapshot.");
        CheckUntouched();
        var copyPath = Path.Combine(output, "Level copy", "copy.slyn");
        var checkpoint = CaptureWorldRecovery(CaptureProject());
        await SaveDetachedProject(copyPath);
        var copy = ProjectArchive.Load(copyPath);
        if (!await checkpoint || !SafeHouseNativeWorldProject.Read(copy, game, cave).Single().Parts[part].AsSpan().SequenceEqual(secondPart)
            || ProjectSession.Read(copy).ProjectId == documentSession!.ProjectId)
            throw new InvalidOperationException("The concurrent project copy missed the open level or reused its identity.");
        CheckUntouched();
        second.Archive.Save(Path.Combine(output, "recovered.slyn"));

        if (!await SaveNativeWorldEdits() || session.Dirty ||
            !SafeHouseNativeWorldProject.Read(original, game, cave).Single().Parts[part].AsSpan().SequenceEqual(secondPart))
            throw new InvalidOperationException("Manual save diverged from the level snapshot.");
        var stopped = nativeWorldTask;
        StopNativeWorld();
        await stopped.WaitAsync(TimeSpan.FromSeconds(25));
        var owner = draft;
        if (!RestoreDraft(owner, second) || !modified || activeWorld != cave || draft != owner)
            throw new InvalidOperationException("Could not restore the level draft into an editable project.");
        ShowNativeWorldTab();
        var reopened = nativeWorldSession!;
        await WaitForNativeWorld(reopened, () => reopened.Ready, TimeSpan.FromSeconds(110));
        RequireSdkEditorWindow(reopened);
        var restored = File.ReadAllBytes(Path.Combine(reopened.ProjectDirectory, "files", part));
        if (!restored.AsSpan().SequenceEqual(secondPart) || ProjectArchive.FileHash(installedPart) != installedHash)
            throw new InvalidOperationException("The original world changed or the recovery bytes were not loaded.");
        // The recovered editor must keep its draft lease and keep checkpointing
        // further edits, even though its package is already marked as modified.
        RunNativeWorldTool(reopened, "focus:33726");
        await WaitForNativeWorld(reopened, () => reopened.Scene.Selection is { Primary: > 0 } selected &&
            reopened.Scene.Objects.TryGetValue(selected.Primary, out var item) && item.Oid == 33726, TimeSpan.FromSeconds(15));
        var reopenedTime = lastDraftUtc;
        RunNativeWorldTool(reopened, "duplicate");
        await WaitForNativeWorld(reopened, () => reopened.Dirty && reopened.RecoveryRevision != null && !worldCheckpoint &&
            !writingDraft && lastDraftUtc != reopenedTime, TimeSpan.FromSeconds(35));
        var latest = SafeHouseNativeWorldProject.Read(owner.Read().Archive, game, cave).Single().Parts[part];
        if (latest.Length <= restored.Length || draft != owner || File.Exists(reopened.Link("saved.txt")))
            throw new InvalidOperationException("The restored level could not update its own draft.");
        reopened.DiscardOnClose = true;
        stopped = nativeWorldTask;
        StopNativeWorld();
        await stopped.WaitAsync(TimeSpan.FromSeconds(25));
        await WaitForDraftCleanup();
        if (!SafeHouseNativeWorldProject.Read(owner.Read().Archive, game, cave).Single().Parts[part].AsSpan().SequenceEqual(restored))
            throw new InvalidOperationException("Discarded level changes remained in the draft.");

        async Task WaitForDraftCleanup()
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(35));
            while (writingDraft || worldCheckpoint) await Task.Delay(50, timeout.Token);
        }

        File.WriteAllLines(Path.Combine(output, "world-recovery-pass.txt"), [
            "o_cave_a · PAL · real in-process editor",
            $"Initial unsaved part: {Convert.ToHexString(SHA256.HashData(firstPart))}",
            $"After undo, manual save and recovered level: {Convert.ToHexString(SHA256.HashData(restored))}",
            $"Updated the same draft after restoring: {Convert.ToHexString(SHA256.HashData(latest))}",
            "Save project copy during another checkpoint preserved dirty level bytes and used a fresh project ID.",
            "Idle checkpoint suppressed. No live project or game data writes by recovery. Discard removed the extra level edit."
        ]);

        void CheckUntouched()
        {
            if (modified || !session.Dirty || session.HasSavedParts || File.Exists(session.Link("saved.txt")) ||
                SafeHouseNativeWorldProject.Count(original, game) != 0 || ProjectArchive.FileHash(baseline) != originalHash ||
                ProjectArchive.FileHash(installedPart) != installedHash)
                throw new InvalidOperationException("Recovery modified the open project, saved level or original world.");
        }
    }
}
