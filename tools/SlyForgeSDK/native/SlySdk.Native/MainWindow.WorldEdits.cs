using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using System.Windows;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string WorldEditsPath = "data/NativeWorldEdits.json";
    private bool buildingWorldMod;
    private List<SafeHouseWorldMods.Draft> worldEdits = [];

    private void LoadWorldEdits()
    {
        var stored = project?.ReadText(WorldEditsPath);
        worldEdits = string.IsNullOrWhiteSpace(stored) ? [] : JsonSerializer.Deserialize<List<SafeHouseWorldMods.Draft>>(stored) ?? [];
    }

    private void QueueWorldMove()
    {
        if (activeInstallation is not { } game || activeWorld is not { } world
            || WorldObjects.SelectedItem is not WorldObjectRow row) return;
        if (!File.Exists(game.RuntimePath))
            throw new InvalidOperationException(T("Koppel een compatibele SafeHouse-runtime op Start.", "Connect a compatible SafeHouse runtime on Welcome."));
        CheckWorldEditRegion(game);
        if (openWorld?.Groups.SelectMany(group => group.Objects).Count(item => item.Oid == row.Object.Oid) != 1)
            throw new InvalidOperationException(T("Dit OID komt vaker voor. Kies een uniek geplaatst object.",
                "This OID is used more than once. Choose a uniquely placed object."));
        var move = new SafeHouseWorldEditing.Move(row.Object.Oid,
            ReadWorldDelta(WorldMoveX.Text), ReadWorldDelta(WorldMoveY.Text), ReadWorldDelta(WorldMoveZ.Text));
        if (move.X == 0 && move.Y == 0 && move.Z == 0) return;
        if (Math.Max(Math.Abs(move.X), Math.Max(Math.Abs(move.Y), Math.Abs(move.Z))) < .01)
            throw new InvalidDataException(T("Gebruik een afstand van minstens 0,01 eenheid.", "Use a movement of at least 0.01 units."));
        EnsureAssetProject();
        worldEdits.Add(new SafeHouseWorldMods.Draft(game.Region, world.Record, move));
        project!.SetText(WorldEditsPath, JsonSerializer.Serialize(worldEdits));
        modified = true;
        WorldMoveX.Text = WorldMoveY.Text = WorldMoveZ.Text = "0";
        UpdateWorldEditControls();
        Log(T($"Verplaatsing opgeslagen in project · {world.Code} · OID {move.Oid}",
            $"Move queued in project · {world.Code} · OID {move.Oid}"));
    }

    private void RemoveLastWorldMove()
    {
        if (activeInstallation is not { } game || activeWorld is not { } world || project is null) return;
        var index = worldEdits.FindLastIndex(draft => draft.Region == game.Region && draft.Record == world.Record && draft.Move is not null);
        if (index < 0) return;
        worldEdits.RemoveAt(index);
        project.SetText(WorldEditsPath, JsonSerializer.Serialize(worldEdits));
        modified = true;
        UpdateWorldEditControls();
    }

    private void CheckWorldEditRegion(SafeHouseInstallations.Installation game)
    {
        if (project is not null && !project.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
            throw new InvalidOperationException(T("Kies op Start de regio van dit project.", "Select the project's region on Welcome."));
    }

    private double ReadWorldDelta(string input)
    {
        if (!double.TryParse(input, NumberStyles.Float, CultureInfo.InvariantCulture, out var value)
            && !double.TryParse(input, NumberStyles.Float, CultureInfo.GetCultureInfo(settings.Language), out value))
            throw new InvalidDataException(T("Vul een afstand in originele wereldeenheden in.", "Enter a distance in original world units."));
        if (!double.IsFinite(value) || Math.Abs(value) > 1_000_000)
            throw new InvalidDataException(T("Gebruik een waarde tussen -1.000.000 en 1.000.000.", "Use a value between -1,000,000 and 1,000,000."));
        return value;
    }

    private void UpdateWorldEditControls()
    {
        UpdatePlaytestControls();
        int count = 0;
        int worldCount = 0;
        bool hasRuntime = activeInstallation is { } installation && File.Exists(installation.RuntimePath);
        if (activeInstallation is { } game)
        {
            count = worldEdits.Count(edit => edit.Region == game.Region) + SafeHouseNativeWorldProject.Count(project, game);
            worldCount = worldEdits.Count(edit => edit.Region == game.Region && edit.Record == activeWorld?.Record)
                + (activeWorld is null ? 0 : SafeHouseNativeWorldProject.Count(project, game, activeWorld));
            if (project is { } archive)
            {
                var scripts = SafeHouseSpliceScripts.Changed(archive).Where(edit => edit.Origin.Region == game.Region).ToArray();
                count += scripts.Length;
                worldCount += scripts.Count(edit => edit.Origin.Record == activeWorld?.Record);
            }
        }
        bool validObject = WorldObjects.SelectedItem is WorldObjectRow { Object: { Oid: > 0 } };
        WorldEditFields.Visibility = validObject ? Visibility.Visible : Visibility.Collapsed;
        WorldEditFields.IsEnabled = hasRuntime && !buildingWorldMod;
        UpdateWorldMeshControls(hasRuntime);
        WorldEditBuild.IsEnabled = hasRuntime && count > 0 && !buildingWorldMod;
        WorldEditPreview.IsEnabled = hasRuntime && activeWorld is { Code: not "dvd_menu" } && worldCount > 0 && worldRender is null;
        WorldEditPreview.Content = T("Preview met mod", "Preview with mod");
        WorldEditUndo.IsEnabled = !buildingWorldMod && activeInstallation is { } currentGame
            && worldEdits.Any(edit => edit.Region == currentGame.Region && edit.Record == activeWorld?.Record && edit.Move is not null);
        WorldEditLabel.Text = T("Verplaats object · Δ X / Y / Z", "Move object · Δ X / Y / Z");
        WorldEditAdd.Content = T("Voeg verplaatsing toe", "Queue move");
        WorldEditBuild.Content = buildingWorldMod ? T("Wereldmod bouwen…", "Building world mod…") : T("Exporteer wereldmod…", "Export world mod…");
        WorldEditUndo.Content = T("Laatste verplaatsing wissen", "Remove last move");
        WorldEditChanges.Text = T($"{worldCount} wijzigingen in deze wereld · Z is omhoog",
            $"{worldCount} changes in this world · Z is up");
    }

    private async void ExportWorldMod()
    {
        if (buildingWorldMod || project is not { } archive) return;
        if (activeInstallation is not { } game)
        {
            LogBuild(T("Kies eerst de SafeHouse-installatie op het startscherm.",
                "Choose the SafeHouse installation on the welcome screen."), OutputLevel.Warning);
            return;
        }
        var drafts = worldEdits.Where(draft => draft.Region == game.Region).ToArray();
        try
        {
            CheckWorldEditRegion(game);
            var scripts = SafeHouseSpliceScripts.Changed(archive);
            var snapshots = SafeHouseNativeWorldProject.Read(archive, game);
            if (drafts.Length == 0 && scripts.Length == 0 && snapshots.Length == 0)
                throw new InvalidOperationException(T("Er zijn geen wereldwijzigingen voor de gekozen installatie.",
                    "There are no world edits for the selected installation."));
            var picker = new SaveFileDialog { FileName = SafeName(archive.Name) + "-world.sly3mod",
                Filter = "SafeHouse world mod|*.sly3mod", DefaultExt = ".sly3mod" };
            if (picker.ShowDialog(this) != true) return;
            buildingWorldMod = true;
            UpdateWorldEditControls();
            LogBuild(T("Wereldmod bouwen…", "Building world mod…"));
            await SafeHouseWorldMods.Build(game, drafts, archive.Manifest, GetTextureReplacements(archive), picker.FileName,
                cover: SafeHouseModCover.ReadFrom(archive), scripts: scripts, assetEntries: archive.Entries, nativeWorlds: snapshots);
            RecordPackageExport(picker.FileName, archive);
            LogBuild(T($"Wereldmod geëxporteerd · {picker.FileName}", $"World mod exported · {picker.FileName}"));
        }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally
        {
            buildingWorldMod = false;
            UpdateWorldEditControls();
        }
    }

    private Dictionary<string, byte[]> GetTextureReplacements(ProjectArchive archive) =>
        textureMappings.ToDictionary(pair => pair.Key, pair => archive.Entries[pair.Value], StringComparer.OrdinalIgnoreCase);

    private async Task SmokeWorldEdits(string output)
    {
        var pal = installedGames.FirstOrDefault(game => game.Region == "Europe" && File.Exists(game.RuntimePath));
        if (pal is null || pal.Worlds.FirstOrDefault(world => world.Code == "v_ext") is not { } venice) return;
        const string part = "Worlds/v_ext/World/002 v_bouncer/Objects.bin";
        var originalPart = Path.Combine(pal.DataDirectory, part);
        if (!File.Exists(originalPart)) return;
        var sourceHash = SHA256.HashData(File.ReadAllBytes(originalPart));

        UseInstallation(pal);
        StartProject("Venice Bouncer Move", "SlyForge SDK", false);
        Show("worlds");
        BrowserRows.SelectedItem = BrowserRows.Items.Cast<BrowserItem>().Single(item => item.Value == venice.Record.ToString(CultureInfo.InvariantCulture));
        CancelWorldRender();
        await worldIndexTask;
        ShowWorldTab(map: false);
        WorldObjectQuery.Text = "30844";
        ShowWorldObjects();
        WorldObjects.SelectedItem = WorldObjects.Items.Cast<WorldObjectRow>().SingleOrDefault(row => row.Object.Oid == 30844)
            ?? throw new InvalidOperationException($"Bouncer OID 30844 is missing from {openWorld?.Code}: {WorldDetails.Text}.");
        WorldMoveX.Text = "125";
        QueueWorldMove();
        if (worldEdits.Count != 1 || !WorldEditBuild.IsEnabled)
            throw new InvalidOperationException("The selected game object did not reach the project edit queue.");
        var cover = SafeHouseModCover.Import(Path.Combine(Assets, "Textures", "dark-wood-albedo.png"));
        var coverPath = SafeHouseModCover.ProjectPath(cover);
        project!.SetCover(coverPath, cover);
        await Capture(Path.Combine(output, "world-edit-venice.png"));
        var projectFile = Path.Combine(output, "Venice-Bouncer-Move.slyn");
        WriteProject(projectFile, false);
        Open(projectFile);
        if (worldEdits is not [{ Record: 3, Move: { Oid: 30844, X: 125 } }] || project?.Cover != coverPath)
            throw new InvalidOperationException("The world edit did not survive the .slyn project roundtrip.");

        var mod = Path.Combine(output, "Venice-Bouncer-Move.sly3mod");
        await SafeHouseWorldMods.Build(pal, worldEdits, project!.Manifest, GetTextureReplacements(project), mod,
            cover: SafeHouseModCover.ReadFrom(project));
        using (var zip = ZipFile.OpenRead(mod))
        {
            if (zip.GetEntry("files/" + part) is not { Length: > 0 })
                throw new InvalidOperationException("The world overlay does not include the changed Bouncer object part.");
            using var info = zip.GetEntry("mod.json")!.Open();
            using var metadata = JsonDocument.Parse(info);
            if (metadata.RootElement.GetProperty("cover").GetString() != SafeHouseModCover.EntryName
                || zip.GetEntry(SafeHouseModCover.EntryName) is not { Length: > 0 })
                throw new InvalidOperationException("The exported world overlay lost its cover image.");
            if (metadata.RootElement.GetProperty("worlds")[0].GetProperty("fnv64").GetString() is not { Length: 16 })
                throw new InvalidOperationException("The exported world overlay lost its source-world guard.");
        }
        if (!sourceHash.AsSpan().SequenceEqual(SHA256.HashData(File.ReadAllBytes(originalPart))))
            throw new InvalidOperationException("The original extracted game part was modified.");
        File.WriteAllText(Path.Combine(output, "world-edit-pass.txt"), "PASS · WPF selection and edit · .slyn roundtrip · native PAL world mod with cover · original part SHA-256 unchanged");
    }
}
