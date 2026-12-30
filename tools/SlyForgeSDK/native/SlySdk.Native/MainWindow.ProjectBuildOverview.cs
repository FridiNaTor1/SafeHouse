using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ProjectBuildOverview(string Target, string Payload, string? Sources, string? ExportIssue, bool RuntimeOutput);

    private static string GuestAssetSummary(string[] paths) =>
        "files/assets/mod · " + string.Join(" · ", paths.GroupBy(p => Path.GetExtension(p).TrimStart('.').ToUpperInvariant())
            .OrderBy(g => g.Key, StringComparer.Ordinal).Select(g => $"{g.Count()} {g.Key}"));

    private ProjectBuildOverview DescribeProjectBuild(ProjectArchive archive, string regions, GuestLevelBudget? savedBudget = null)
    {
        if (GuestWorkspace.IsGuest(archive))
        {
            var sample = GuestBehavior.Kind(archive) switch
            {
                "jetpack" or "coupe" => archive.Name,
                _ => null
            };
            var payloadLabel = sample is null ? "mod.json · binaries/main.wasm" : $"{sample} · WebAssembly · JSON · GLB";
            if (GuestBehavior.Kind(archive) == "jetpack") payloadLabel += " · WAV";
            if (GuestShaders.Present(archive))
                payloadLabel += archive.Entries.ContainsKey(GuestShaders.Pipeline) ? " · GLSL · pipeline" : " · GLSL";
            if (ObjectSamples.Of(archive) is { } sampleObject)
                payloadLabel += sampleObject.Ability ? " · JSON · GLB · WAV" : " · JSON · GLB";
            try
            {
                var doc = System.Text.Json.Nodes.JsonNode.Parse(archive.ReadText(GuestWorkspace.Manifest))?.AsObject()
                    ?? throw new InvalidDataException("Expected a JSON object.");
                var required = GuestLibrary.ReadDependencies(doc);
                var grants = GuestLibrary.ReadPermissions(doc);
                _ = GuestLibrary.ReadLaunch(doc);
                var assets = GuestLibrary.ReadAssets(doc);
                if (assets.Length > 0) payloadLabel += "\n" + GuestAssetSummary(assets);
                var levelFiles = archive.Entries.Keys.Where(GuestLevelObjectPath).ToArray();
                var budget = savedBudget ?? GuestLevelBudget.Read(archive);
                if (budget.Count > 0) payloadLabel += "\n" + LevelBudgetSummary(budget);
                if (!budget.Fits)
                    return new(".sly3mod · wasm32 · " + T("Controleer limieten", "Check limits"), payloadLabel, null,
                        LevelBudgetAdvice(budget), true);
                if (budget.MissingEditions && GuestLevelParts.MissingLevels(archive) is { Length: > 0 } missing)
                    return new(".sly3mod · wasm32 · " + T("Onvolledig", "Incomplete"), payloadLabel, null,
                        GuestMissingLevelMessage(missing), true);
                var openEdit = nativeWorldSession is { Ready: true, RuntimeDirty: true } pending && archive == project ? pending : null;
                if (levelFiles.Length > 0 || openEdit != null)
                {
                    regions = openEdit != null ? GameLabel(openEdit.Game) :
                        string.Join(" / ", GuestEditions(archive).Select(r => r == "Europe" ? "PAL" : r));
                    var codes = levelFiles.Select(file => file.Split('/').ElementAtOrDefault(6)).Append(openEdit?.World.Code)
                        .OfType<string>().Distinct().Order().ToArray();
                    payloadLabel += "\n" + string.Join(", ", codes) + " · Objects.bin";
                    if (openEdit != null)
                        payloadLabel += T(" · Bewaren bij build", " · Save on build");
                    grants = [.. grants, GuestLevelParts.Permission];
                }
                var profiles = GuestAtmosphere.Saved(archive);
                if (profiles.Length > 0)
                {
                    grants = GuestAtmosphere.RequestPermissions(grants);
                    payloadLabel += "\n" + GuestAtmosphere.Summary(profiles, T);
                }
                if (required.Length > 0)
                    payloadLabel += "\n" + T("Vereist · ", "Requires · ") +
                        string.Join(", ", required.Select(d => $"{d.Id} {d.Version}".TrimEnd()));
                payloadLabel += "\n" + T("Rechten · ", "Permissions · ") + string.Join(", ", grants);
            }
            catch (Exception issue) when (issue is JsonException or InvalidOperationException or ArgumentException or IOException or InvalidDataException)
            {
                return new($".sly3mod · wasm32 · {regions}", payloadLabel, null,
                    T("Controleer manifest.json. ", "Check manifest.json. ") + issue.Message, true);
            }
            return new($".sly3mod · wasm32 · {regions} · " + (ObjectSamples.Mode(archive) is { } objectMode ? VehicleTestLocation(objectMode)
                : SeaTrial.IsProject(archive) ? SeaTrial.World
                : archive == project && ArenaTestWorld ? T("Testwereld", "Test World") : PreferFreeRoam
                ? FreeRoamLabel : PlaytestTarget(activeInstallation is { } selected ? DefaultModPlaytestWorld(selected) : null)),
                payloadLabel, T("Projectbron · ", "Project source · ") + "src/ · include/ · manifest.json" +
                    (SafeHouseNativeWorldProject.HasSaved(archive) ? T(" · Levelwijzigingen in .slyn", " · Level edits in .slyn") : ""),
                archive == project && HasUnsupportedGuestChanges ? UnsupportedGuestChanges : null, true);
        }
        if (ExportsDesignedLevel) return DescribeLevelPackage(archive);
        if (IsJetpackProject)
        {
            var jetpack = DescribeJetpackBuild(archive);
            return new(jetpack.Target, jetpack.Payload, null, jetpack.Issue, true);
        }

        var game = activeInstallation;
        var runtime = File.Exists(game?.RuntimePath);
        var atmosphere = SafeHouseNativeWorldProject.HasAtmosphere(archive);
        var activeAtmosphere = game != null && SafeHouseNativeWorldProject.HasAtmosphere(archive, game);
        var sharedAtmosphere = false;
        var matchingEdition = game is not null && archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase);
        var dirtyWorld = nativeWorldSession is { Ready: true, RuntimeDirty: true };
        var savedWorld = SafeHouseNativeWorldProject.HasSaved(archive);
        var lua = archive.Entries.ContainsKey(SafeHouseLuaMods.ProjectSource);
        var stockGadgets = SafeHouseGadgetTuning.HasEdits(archive);
        var ownGadgets = SafeHouseGadgetDefinitions.HasEdits(archive);
        var player = SafeHousePlayerModelMod.HasEdits(archive);
        var vehicle = SafeHouseVehicleAppearance.HasBinding(archive);
        var payload = new List<string>();
        var boundModels = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var packagedSplice = new HashSet<string>(StringComparer.Ordinal);
        string? exportIssue = null;
        var native = dirtyWorld || savedWorld || atmosphere || worldEdits.Count > 0 || stockGadgets || ownGadgets || player || vehicle;
        try
        {
            var splice = SafeHouseSpliceScripts.Changed(archive);
            native |= splice.Length > 0;
            var worldDrafts = worldEdits.Where(edit => game is null || edit.Region == game.Region).ToArray();
            var savedWorlds = game?.Worlds.Where(world => SafeHouseNativeWorldProject.Count(archive, game, world) > 0).ToArray() ?? [];
            var pendingWorld = dirtyWorld && (game is null || nativeWorldSession?.Game.Region == game.Region);
            var pendingWorldCode = pendingWorld ? nativeWorldSession?.World.Code : null;
            var worldNames = worldDrafts.Select(edit => game?.Worlds.FirstOrDefault(world => world.Record == edit.Record)?.Code)
                .Concat(savedWorlds.Select(world => world.Code)).Append(pendingWorldCode)
                .OfType<string>().Distinct(StringComparer.Ordinal).Take(4).ToArray();

            if (lua)
            {
                var source = archive.ReadText(SafeHouseLuaMods.ProjectSource);
                var libraries = archive.Entries.Keys.Count(SafeHouseLuaLibraries.IsSource);
                payload.Add(source == SafeHouseLuaMods.HelloWorldSource
                    ? T("Lua-hook (Hello world)", "Lua hook (Hello world)")
                    : T("Lua-hook (Runtime.lua)", "Lua hook (Runtime.lua)"));
                if (libraries > 0) payload.Add(T($"Lua-modules ({libraries})", $"Lua modules ({libraries})"));
                if (string.IsNullOrWhiteSpace(source))
                    exportIssue = T("Vul Runtime.lua in of verwijder het bestand.", "Fill in Runtime.lua or remove the file.");
            }
            if (textureMappings.Count > 0)
            {
                payload.Add(T($"Texturevervangingen ({textureMappings.Count})", $"Texture replacements ({textureMappings.Count})"));
                if (textureMappings.Values.Any(asset => !archive.Entries.ContainsKey(asset)))
                    exportIssue = T("Vervang of ontkoppel ontbrekende PNG’s.", "Replace or unmap missing PNGs.");
            }
            if (activeAtmosphere)
            {
                sharedAtmosphere = SharedEnvironmentExport(archive, game!, splice.Length != 0);
                var environments = game!.Worlds.Count(world => SafeHouseNativeWorldProject.HasAtmosphere(archive, game, world));
                var scope = sharedAtmosphere ? "PAL / USA" : T($"alleen {EditionLabel(game!)}", $"{EditionLabel(game!)} only");
                payload.Add(T($"Levelomgeving ({environments}) · {scope}", $"Level environment ({environments}) · {scope}"));
            }
            if (worldDrafts.Length > 0 || savedWorlds.Length > 0 || pendingWorld)
            {
                var worlds = worldNames.Length > 0 ? $" · {string.Join(", ", worldNames.Take(3))}{(worldNames.Length > 3 ? "…" : "")}" : "";
                var edits = worldDrafts.Length + savedWorlds.Length;
                if (edits > 0) payload.Add(T($"Wereldwijzigingen ({edits}){worlds}", $"World edits ({edits}){worlds}"));
                if (pendingWorld)
                    payload.Add(T($"Open wereld bewaren · {pendingWorldCode}", $"Save open world · {pendingWorldCode}"));
                foreach (var mesh in worldDrafts.Select(edit => edit.Mesh).OfType<SafeHouseWorldMeshes.Draft>())
                {
                    if (archive.Entries.ContainsKey(mesh.Asset)) boundModels.Add(mesh.Asset);
                    else exportIssue = T($"Koppel het ontbrekende wereldmodel opnieuw · {mesh.Asset}",
                        $"Relink the missing world model · {mesh.Asset}");
                }
            }
            if (splice.Length > 0)
            {
                payload.Add(T($"Gewijzigde Splice ({splice.Length})", $"Changed Splice ({splice.Length})"));
                packagedSplice.UnionWith(splice.Select(edit => edit.Origin.SourcePath));
            }
            if (stockGadgets)
            {
                var overrides = SafeHouseGadgetTuning.PackageEntries(archive.Entries).Count();
                payload.Add(T($"Originele gadgetinstellingen ({overrides})", $"Stock gadget overrides ({overrides})"));
            }
            if (ownGadgets)
            {
                var files = SafeHouseGadgetDefinitions.PackageEntries(archive.Entries, archive.Manifest).ToArray();
                var definitions = SafeHouseGadgetDefinitions.Read(archive);
                foreach (var mounted in definitions.Where(item => item.Value.Attachment is not null))
                    boundModels.Add(SafeHouseGadgetModels.ProjectPath(mounted.Key));
                payload.Add(T($"Gadgets ({definitions.Count})", $"Custom gadgets ({definitions.Count})"));
                var models = files.Count(entry => entry.Path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase));
                var sounds = files.Count(entry => entry.Path.EndsWith(".wav", StringComparison.OrdinalIgnoreCase));
                if (models > 0) payload.Add($"GLB ({models})");
                if (sounds > 0) payload.Add($"WAV ({sounds})");
            }
            if (player && SafeHousePlayerModelMod.Read(archive) is { } definition)
            {
                payload.Add(T("Speelbaar Sly-model (GLB)", "Playable Sly model (GLB)"));
                boundModels.Add(definition.Asset);
            }
            if (vehicle && SafeHouseVehicleAppearance.Read(archive) is { } binding)
            {
                payload.Add(binding.Addon ? T("Bestuurbaar voertuig (GLB, koppelpunten en instellingen)",
                    "Drivable vehicle (GLB, mounts and settings)") : T("RC-auto · eigen carrosserie en wielen", "RC car · custom body and wheels"));
                boundModels.Add(binding.Asset);
            }
            if (native && game is null)
                exportIssue ??= T("Koppel de uitgepakte speldata op Start.", "Connect the extracted game data on Start.");
            else if (native && (!matchingEdition || atmosphere && !activeAtmosphere || lua && worldEdits.Count > 0 && worldDrafts.Length == 0
                || splice.Any(edit => edit.Origin.Region != game!.Region)))
                exportIssue ??= T("Kies op Start de editie van de native spelwijzigingen.",
                    "Choose the edition of the native game changes on Start.");
            else if (native && !lua && worldDrafts.Length == 0 && savedWorlds.Length == 0 && !pendingWorld && !activeAtmosphere
                && splice.Length == 0 && !stockGadgets && !ownGadgets && !player && !vehicle)
                exportIssue ??= T("Kies de editie met een opgeslagen spelwijziging.",
                    "Choose the edition with a saved game change.");
            else if (!runtime && (worldDrafts.Length > 0 || splice.Length > 0 || stockGadgets || pendingWorld || vehicle))
                exportIssue ??= T("Koppel de SafeHouse-runtime voor deze spelwijzigingen.",
                    "Connect the SafeHouse runtime for these game changes.");
        }
        catch (Exception issue) when (issue is InvalidDataException or IOException or InvalidOperationException or JsonException)
        {
            native = true;
            exportIssue = issue.Message;
        }

        var package = lua || native || textureMappings.Count > 0;
        var regional = dirtyWorld || savedWorld || atmosphere || worldEdits.Count > 0 || stockGadgets ||
            player || packagedSplice.Count > 0 || (native && textureMappings.Count > 0);
        var targetRegion = sharedAtmosphere ? "Sly 3 PAL / USA" :
            regional && matchingEdition ? GameLabel(game!) : $"Sly 3 {regions}";
        var target = $".{(package ? "sly3mod" : "slyn")} · {targetRegion}";
        if (game is not null && (runtime || activeAtmosphere && File.Exists(PlaytestInstallation(game, false).RuntimePath))
            && (!package || matchingEdition))
        {
            var test = package && PreferFreeRoam ? FreeRoamLabel : PlaytestTarget(package ? DefaultModPlaytestWorld(game) : CurrentPlaytestWorld);
            var key = ShortcutKey("playtest");
            target += package ? $" · {key} · {test}" : T($" · {key} origineel · {test}", $" · {key} original game · {test}");
        }

        var sources = new List<string>();
        var prefabs = installedGames.DistinctBy(item => item.Region)
            .Sum(item => SafeHouseNativeWorldProject.PrefabCount(archive, item));
        if (prefabs > 0) sources.Add(T($"Levelprefabs ({prefabs})", $"Level prefabs ({prefabs})"));
        if (scene.Count > 0) sources.Add(T($"Projectscène ({scene.Count})", $"Project scene ({scene.Count})"));
        var unboundModels = archive.Entries.Keys.Count(path => path.StartsWith("assets/models/", StringComparison.OrdinalIgnoreCase)
            && path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) && !boundModels.Contains(path));
        if (unboundModels > 0)
            sources.Add(T($"Losse GLB’s en eventuele animaties ({unboundModels})", $"Unbound GLB models and any clips ({unboundModels})"));
        var unboundTextures = CountProjectAssets(archive, ".png")
            - textureMappings.Values.Distinct(StringComparer.OrdinalIgnoreCase).Count(path => archive.Entries.ContainsKey(path));
        if (unboundTextures > 0)
            sources.Add(T($"Losse textures ({unboundTextures})", $"Unmapped textures ({unboundTextures})"));
        if (archive.Entries.ContainsKey("data/Mission.json") || archive.Entries.ContainsKey("scripts/Mission.lua"))
            sources.Add(T("Missieconcept", "Mission draft"));
        var scripts = archive.Entries.Keys.Count(path => IsProjectScriptFile(path)
            && path != SafeHouseLuaMods.ProjectSource && !ScriptFiles.Contains(path, StringComparer.Ordinal)
            && (!vehicle || path != SafeHouseVehicleAppearance.SettingsPath)
            && !packagedSplice.Contains(path) && !IsNativeSource(path) && !SafeHouseGadgetDefinitions.IsSource(path)
            && (!lua || !SafeHouseLuaLibraries.IsSource(path)));
        if (scripts > 0) sources.Add(T($"Losse scripts en data ({scripts})", $"Standalone scripts and data ({scripts})"));
        var cpp = archive.Entries.Keys.Count(IsNativeSource);
        if (cpp > 0) sources.Add($"C++ ({cpp})");
        var projectSource = sources.Count > 0
            ? T("Alleen in .slyn · ", "In .slyn only · ") + string.Join(" · ", sources) : null;

        var packText = payload.Count > 0
            ? T("Pakket · ", "Package · ") + string.Join(" · ", payload)
            : package ? T("Pakketinhoud wacht op de passende speldata.", "Package contents need the matching game data.")
                : T("Bewerkbaar projectpakket", "Editable project package");
        return new(target, packText, projectSource, exportIssue, package);
    }
}
