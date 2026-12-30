using System.IO;
using System.IO.Compression;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use real game records, separate profiles and the normal in-process editor.
    private async Task SmokePrefabs(string output)
    {
        bool usa = Environment.GetCommandLineArgs().Contains("--usa");
        Run(usa ? "language-nl" : "language-en");
        var game = installedGames.Single(item => item.Region == (usa ? "USA" : "Europe")) with { RuntimePath = null };
        installedGames = [game];
        UseInstallation(game);
        StartProject("Twin Lanterns", "SlyForge", demo: false, includeSourceExamples: false);
        var original = project!;
        original.UpdateMetadata(original.Name, original.Author, "1.0.0", "Level prefab regression", null, "world");
        recoveryFolder = Path.Combine(output, "drafts");
        var cave = game.Worlds.Single(item => item.Code == "o_cave_a");
        const string part = "Worlds/o_cave_a/World/166 o_cave_a/Objects.bin";
        var installed = Path.Combine(game.DataDirectory, part);
        var stock = File.ReadAllBytes(installed);
        var source = Path.Combine(output, "source.slyn");
        CaptureProject().Save(source);
        var before = ProjectArchive.FileHash(source);
        modified = false;
        var image = Path.Combine(output, "palette.png");
        Run("worlds");
        OpenWorldSelection(cave, $"select:33726;selectadd:33740;prefabsave:Lamps;select:33726;prefabsave:Lamps;dock:1;tab:prefabs;wait:8;shot:{image}");
        var session = nativeWorldSession!;
        await WaitForNativeWorld(session, () => session.Ready && File.Exists(image), TimeSpan.FromSeconds(110));
        RequireSdkEditorWindow(session);
        var template = Path.Combine(session.ProjectDirectory, "prefabs", "Lamps.prefab.json");
        if (!session.Dirty || session.RuntimeDirty || LevelBoundTest || !session.HasPrefabFiles || session.HasSavedParts)
            throw new InvalidOperationException("Template creation must dirty the authoring project only.");
        var definition = File.ReadAllBytes(template);
        using var content = JsonDocument.Parse(definition);
        if (!content.RootElement.GetProperty("members").EnumerateArray().Select(m => m.GetProperty("oid").GetInt32())
            .Order().SequenceEqual(new[] { 33726, 33740 }))
            throw new InvalidOperationException("Group members lost or overwritten with a duplicate name.");
        await WaitForNativeWorld(session, () => lastDraftUtc != null && !writingDraft && !worldCheckpoint &&
            session.Scene.Snapshot != null && session.Panel == "world-prefabs", TimeSpan.FromSeconds(35));
        var owner = draft!;
        var backup = owner.Read();
        CheckTemplate(backup.Archive, false);
        var copyPath = Path.Combine(output, "portable", "Lamps.slyn");
        await SaveDetachedProject(copyPath);
        var copy = ProjectArchive.Load(copyPath);
        CheckTemplate(copy, false);
        if (modified || !session.Dirty || ProjectArchive.FileHash(source) != before ||
            SafeHouseNativeWorldProject.HasAuthoringData(original, game, cave))
            throw new InvalidOperationException("The level checkpoint modified the live project.");
        RunNativeWorldTool(session, "world-prefabs");
        await WaitForNativeWorld(session, () => session.Panel != "world-prefabs", TimeSpan.FromSeconds(10));
        OpenWorldOutliner();
        var inventory = worldOutliner ?? throw new InvalidOperationException("Missing level inventory.");
        try
        {
            PressInventoryButton(inventory.Placement, "world-prefabs");
            await WaitForNativeWorld(session, () => session.Panel == "world-prefabs", TimeSpan.FromSeconds(10));
        }
        finally { inventory.Close(); }
        if (!await SaveNativeWorldEdits() || session.Dirty)
            throw new InvalidOperationException("Template-only manual save failed.");
        CheckTemplate(original, false);
        await Stop();
        if (!RestoreDraft(owner, backup) || !modified || activeWorld != cave || draft != owner)
            throw new InvalidOperationException("The template-only draft lost its world.");
        var dragged = Path.Combine(output, "dragged.png");
        StartNativeWorld(game, cave, $"select:33726;dock:1;tab:prefabs;wait:8;prefabgesture:cancel;wait:30;prefabgesture:drop;wait:8;shot:{dragged}");
        var next = nativeWorldSession!;
        await WaitForNativeWorld(next, () => next.Ready && File.Exists(dragged), TimeSpan.FromSeconds(110));
        RequireSdkEditorWindow(next);
        if (!next.Dirty || !next.RuntimeDirty || !LevelBoundTest || DefaultModPlaytestWorld(game) != cave)
            throw new InvalidOperationException("Pointer playback did not place the selected group on the cave surface.");
        var draggedCopy = await Checkpoint();
        CheckTemplate(draggedCopy, true);
        var draggedParts = SafeHouseNativeWorldProject.Read(draggedCopy, game, cave).Single().Parts[part];
        if (BitConverter.ToInt16(draggedParts) != BitConverter.ToInt16(stock) + 2)
            throw new InvalidOperationException("Cancel and drop should produce a single group.");
        await History("undo");
        CheckTemplate(await Checkpoint(), false);
        if (next.RuntimeDirty || LevelBoundTest)
            throw new InvalidOperationException("Undo left F5 bound to a template-only level.");
        if (!await SaveNativeWorldEdits() || next.Dirty) throw new InvalidOperationException("Saving after undo failed.");
        CheckTemplate(project!, false);
        await Stop();
        // Repeat the drag with the scatter brush on real collision. The two
        // source lights must be copied as a group for each of the three dots.
        var painted = Path.Combine(output, "brush.png");
        StartNativeWorld(game, cave, $"select:33726;dock:1;tab:prefabs;scatterbrush:small;wait:8;prefabgesture:cancel;wait:30;prefabgesture:drop;wait:8;shot:{painted}");
        next = nativeWorldSession!;
        await WaitForNativeWorld(next, () => next.Ready && File.Exists(painted), TimeSpan.FromSeconds(110));
        RequireSdkEditorWindow(next);
        var brushed = await Checkpoint();
        CheckTemplate(brushed, true);
        var brushParts = SafeHouseNativeWorldProject.Read(brushed, game, cave).Single().Parts[part];
        if (BitConverter.ToInt16(brushParts) != BitConverter.ToInt16(stock) + 6 || brushParts.Length != stock.Length + 3 * 234)
            throw new InvalidOperationException("One stroke must place three complete two-light groups.");
        await History("undo");
        CheckTemplate(await Checkpoint(), false);
        await History("redo");
        if (!SafeHouseNativeWorldProject.Read(await Checkpoint(), game, cave).Single().Parts[part].AsSpan().SequenceEqual(brushParts))
            throw new InvalidOperationException("The brush pattern changed on redo.");
        if (!await SaveNativeWorldEdits() || next.Dirty) throw new InvalidOperationException("Stroke save failed.");
        var pattern = Path.Combine(output, "Pattern.slyn");
        WriteProject(pattern, false);
        var restoredPattern = ProjectArchive.Load(pattern);
        CheckTemplate(restoredPattern, true);
        var paintedLevels = SafeHouseNativeWorldProject.Read(restoredPattern, game, cave);
        if (!paintedLevels.Single().Parts[part].AsSpan().SequenceEqual(brushParts))
            throw new InvalidOperationException("The saved project changed the brush pattern.");
        await Stop();
        await SafeHouseWorldMods.Build(game, [], restoredPattern.Manifest, new Dictionary<string, byte[]>(),
            Path.Combine(output, "Pattern.sly3mod"), nativeWorlds: paintedLevels);
        // Keep the original single-placement regression independent of this stroke.
        CheckTemplate(backup.Archive, false);
        if (!RestoreDraft(owner, backup)) throw new InvalidOperationException("Cannot restore the unplaced template.");
        var placed = Path.Combine(output, "placed.png");
        StartNativeWorld(game, cave, $"prefabplace:Lamps:440,275,250;dock:1;tab:prefabs;wait:8;shot:{placed}");
        next = nativeWorldSession!;
        await WaitForNativeWorld(next, () => next.Ready && File.Exists(placed), TimeSpan.FromSeconds(110));
        RequireSdkEditorWindow(next);
        if (next.ProjectDirectory == session.ProjectDirectory || !next.Dirty ||
            !definition.AsSpan().SequenceEqual(File.ReadAllBytes(Path.Combine(next.ProjectDirectory, "prefabs", "Lamps.prefab.json"))))
            throw new InvalidOperationException("The recovered group did not place in a clean profile.");
        var expected = await Checkpoint();
        CheckTemplate(expected, true);
        var changed = SafeHouseNativeWorldProject.Read(expected, game, cave).Single().Parts[part];
        if (BitConverter.ToInt16(changed) != BitConverter.ToInt16(stock) + 2 || changed.Length != stock.Length + 234)
            throw new InvalidOperationException("Expected two complete light records.");
        await History("undo");
        CheckTemplate(await Checkpoint(), false);
        await History("redo");
        CheckTemplate(await Checkpoint(), true);
        if (!await SaveNativeWorldEdits() || next.Dirty) throw new InvalidOperationException("Placement save failed.");
        var saved = Path.Combine(output, "placed.slyn");
        WriteProject(saved, false);
        var reopened = ProjectArchive.Load(saved);
        CheckTemplate(reopened, true);
        var snapshots = SafeHouseNativeWorldProject.Read(reopened, game, cave);
        if (!snapshots.Single().Parts[part].AsSpan().SequenceEqual(changed))
            throw new InvalidOperationException("Undo + redo changed prefab placement bytes.");
        await Stop();
        var package = Path.Combine(output, "Lamps.sly3mod");
        await SafeHouseWorldMods.Build(game, [], reopened.Manifest, new Dictionary<string, byte[]>(), package, nativeWorlds: snapshots);
        using var zip = ZipFile.OpenRead(package);
        if (zip.Entries.Any(e => e.FullName.StartsWith("editor/") || e.FullName.StartsWith("prefabs/") || e.FullName.EndsWith(".prefab.json")) ||
            zip.GetEntry("files/" + part) is not { } entry)
            throw new InvalidOperationException("Runtime export leaked authoring assets or missed the level patch.");
        using var packed = new MemoryStream();
        using (var stream = entry.Open()) stream.CopyTo(packed);
        if (!packed.ToArray().AsSpan().SequenceEqual(changed) || !stock.AsSpan().SequenceEqual(File.ReadAllBytes(installed)))
            throw new InvalidOperationException("Package differs from .slyn or the original installation changed.");
        File.WriteAllLines(Path.Combine(output, "prefabs-pass.txt"), [
            $"{game.Region} · {cave.Code} · 33726 + 33740 · nested inventory action and native palette",
            "Duplicate name refused, project-only template, autosave, portable copy, manual save, recovery into new profile",
            "Brush cancel and ground drop, three full groups, one undo, redo, save, reopen and export",
            "Pointer cancel, drop onto actual geometry and undo. Two records in one edit, undo, redo, save, reopen, export without templates",
            $"Bytes {stock.Length} -> {changed.Length} · original unchanged · {ProjectArchive.FileHash(package)}"
        ]);

        void CheckTemplate(ProjectArchive archive, bool hasPlacement)
        {
            if (SafeHouseNativeWorldProject.PrefabCount(archive, game, cave) != 1 ||
                SafeHouseNativeWorldProject.HasSaved(archive) != hasPlacement ||
                SafeHouseNativeWorldProject.Count(archive, game) != (hasPlacement ? 1 : 0) ||
                !archive.Entries.Single(e => e.Key.EndsWith("/Lamps.prefab.json")).Value.AsSpan().SequenceEqual(definition))
                throw new InvalidOperationException($"Unexpected prefab state, placed={hasPlacement}.");
        }

        async Task History(string action)
        {
            var revision = ReadNativeIndicator(next.Link("recovery-revision.txt"));
            if (!TryNativeHistory(action)) throw new InvalidOperationException($"Could not {action}.");
            await WaitForNativeWorld(next, () => ReadNativeIndicator(next.Link("recovery-revision.txt")) is { } updated &&
                updated != revision, TimeSpan.FromSeconds(12));
        }

        async Task<ProjectArchive> Checkpoint()
        {
            var archive = CaptureProject();
            if (!await CaptureWorldRecovery(archive)) throw new InvalidOperationException("No placement checkpoint.");
            return archive;
        }

        async Task Stop()
        {
            var task = nativeWorldTask;
            StopNativeWorld();
            await task.WaitAsync(TimeSpan.FromSeconds(25));
        }
    }
}
