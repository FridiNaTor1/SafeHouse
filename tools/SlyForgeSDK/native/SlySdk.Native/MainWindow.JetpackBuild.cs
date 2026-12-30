using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Task jetpackValidation = Task.CompletedTask;
    private bool jetpackValidationRunning;

    private sealed record JetpackTarget(SafeHouseInstallations.World? World, string Label, string? Issue);

    private sealed record JetpackBuildPlan(
        ProjectArchive Package, SafeHouseInstallations.Installation Game,
        SafeHouseInstallations.World World, SafeHouseWorldMods.Draft[] Drafts,
        SafeHouseSpliceScripts.Draft[] Scripts, SafeHouseNativeWorldProject.Snapshot[] Snapshots,
        Dictionary<string, byte[]> Textures, string Payload);

    private JetpackTarget GetJetpackTarget(ProjectArchive archive, SafeHouseInstallations.Installation? game,
        SafeHouseInstallations.World? requested = null)
    {
        var editions = string.Join(" / ", archive.Regions.Select(region => region == "Europe" ? "PAL" : region));
        if (game is null)
            return new(null, $"Sly 3 {editions} · .sly3mod",
                T("Koppel de uitgepakte speldata op Start.", "Connect the extracted game data on Start."));

        var desired = requested ?? DefaultModPlaytestWorld(game);
        var code = desired?.Code ?? "v_ext";
        var world = game.Worlds.FirstOrDefault(item => item.Code == code);
        var bound = archive == project && (worldEdits.Count > 0 || nativeWorldSession is { Ready: true, RuntimeDirty: true }
            || textureMappings.Count > 0 || HasSpliceEdits) || SafeHouseNativeWorldProject.HasSaved(archive)
            || SafeHouseNativeWorldProject.HasAtmosphere(archive) || SafeHousePlayerModelMod.HasEdits(archive)
            || SafeHouseGadgetTuning.HasEdits(archive);
        var export = bound ? GameLabel(game) : $"Sly 3 {editions}";
        var label = $".sly3mod · {export} · {ShortcutKey("playtest")} · {GameLabel(game)} · {code}";
        if (!archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
            return new(null, label, T($"Dit project is voor {editions}. Kies die installatie op Start.",
                $"This project targets {editions}. Choose that installation on Start."));
        if (world is null)
            return new(null, label, T($"De testwereld {code} ontbreekt in de gekozen installatie.",
                $"The test world {code} is missing from the selected installation."));
        return new(world, label, File.Exists(game.RuntimePath) ? null
            : T("Koppel een compatibele SafeHouse-runtime op Start.", "Connect a compatible SafeHouse runtime on Start."));
    }

    private (string Target, string Payload, string? Issue) DescribeJetpackBuild(ProjectArchive archive)
    {
        var target = GetJetpackTarget(archive, activeInstallation);
        try
        {
            return (target.Label, DescribeJetpackPayload(archive), target.Issue);
        }
        catch (Exception issue) when (issue is InvalidDataException or IOException or InvalidOperationException or System.Text.Json.JsonException)
        {
            return (target.Label, "", target.Issue ?? issue.Message);
        }
    }

    private string DescribeJetpackPayload(ProjectArchive archive)
    {
        var files = SafeHouseGadgetDefinitions.PackageEntries(archive.Entries, archive.Manifest).ToArray();
        if (files.Length == 0)
            throw new InvalidDataException(T("Voeg een Jetpack-variant toe om een speelbare mod te bouwen.",
                "Add a Jetpack variant to build a playable mod."));

        var playerFiles = SafeHousePlayerModelMod.HasEdits(archive) ? 1 : 0;
        var json = playerFiles + files.Count(entry => entry.Path.EndsWith(".json", StringComparison.OrdinalIgnoreCase));
        var models = playerFiles + files.Count(entry => entry.Path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase));
        var sounds = files.Count(entry => entry.Path.EndsWith(".wav", StringComparison.OrdinalIgnoreCase));
        var nativeSources = archive.Entries.Keys.Count(IsNativeSource);
        var payload = $"{json} JSON · {models} GLB · {sounds} WAV";
        if (archive.Entries.ContainsKey(SafeHouseLuaMods.ProjectSource)) payload += " · " + T("Lua-wereldhook", "Lua world hook");
        if (nativeSources > 0)
            payload += "\n" + T($"C++ in .slyn ({nativeSources}) · alleen bronbestanden.",
                $"C++ in .slyn ({nativeSources}) · source files only.");
        return payload;
    }

    private JetpackBuildPlan GetJetpackBuildPlan(ProjectArchive source, SafeHouseInstallations.Installation? game,
        SafeHouseInstallations.World? requested = null)
    {
        var target = GetJetpackTarget(source, game, requested);
        if (target.Issue is { } issue) throw new InvalidOperationException(issue);
        var package = source.Snapshot();
        var payload = DescribeJetpackPayload(package);
        var drafts = worldEdits.Where(edit => edit.Region == game!.Region).ToArray();
        return new(package, game!, target.World!, drafts, SafeHouseSpliceScripts.Changed(package),
            SafeHouseNativeWorldProject.Read(package, game!), GetTextureReplacements(package), payload);
    }

    private async Task RequireCustomGadgetRuntime(SafeHouseInstallations.Installation game, ProjectArchive archive)
    {
        await SafeHousePlaytest.RequireCapability(game, SafeHouseGadgetDefinitions.VersionArgument,
            SafeHouseGadgetDefinitions.Version, T("Gebruik een SafeHouse-runtime met ondersteuning voor eigen gadgets.",
                "Use a SafeHouse runtime with custom gadget support."), CancellationToken.None);
        if (SafeHouseGadgetDefinitions.UsesExtendedHud(archive))
            await SafeHousePlaytest.RequireCapability(game, SafeHouseGadgetDefinitions.HudVersionArgument,
                SafeHouseGadgetDefinitions.HudVersion, T("Gebruik een SafeHouse-runtime met ondersteuning voor Jetpack-HUD en vertalingen.",
                    "Use a SafeHouse runtime with Jetpack HUD and translation support."), CancellationToken.None);
        if (SafeHouseGadgetDefinitions.UsesCustomAudio(archive))
            await SafeHousePlaytest.RequireCapability(game, SafeHouseGadgetDefinitions.AudioVersionArgument,
                SafeHouseGadgetDefinitions.AudioVersion, T("Gebruik een SafeHouse-runtime met ondersteuning voor eigen gadgetgeluiden.",
                    "Use a SafeHouse runtime with custom gadget audio support."), CancellationToken.None);
        if (SafeHouseGadgetDefinitions.UsesAttachment(archive))
            await SafeHousePlaytest.RequireCapability(game, SafeHouseGadgetModels.VersionArgument,
                SafeHouseGadgetModels.Version, T("Gebruik een SafeHouse-runtime met ondersteuning voor gekoppelde gadgetmodellen.",
                    "Use a SafeHouse runtime with gadget model attachment support."), CancellationToken.None);
    }

    private async Task<SafeHouseLuaLibraries.SourceMap?> BuildJetpackPackage(JetpackBuildPlan plan, string destination,
        DirectoryInfo session)
    {
        var archive = plan.Package;
        var game = plan.Game;
        await RequireCustomGadgetRuntime(game, archive);
        if (SafeHousePlayerModelMod.HasEdits(archive))
            await SafeHousePlayerModelMod.CheckRuntimeModel(game, archive, session,
                T("Gebruik een SafeHouse-runtime met ondersteuning voor speelbare modellen.",
                    "Use a SafeHouse runtime with playable model support."),
                T("SafeHouse kan deze GLB niet als speelbaar Sly-model laden.",
                    "SafeHouse could not load this GLB as a playable Sly model."), CancellationToken.None);
        if (archive.Entries.ContainsKey(SafeHouseLuaMods.ProjectSource))
        {
            await SafeHouseLuaMods.RequireRuntime(game, LuaRuntimeRequired);
            return await SafeHouseLuaMods.Build(archive, game, plan.Drafts, plan.Textures, destination,
                scripts: plan.Scripts, nativeWorlds: plan.Snapshots);
        }
        if (SafeHouseGadgetTuning.HasEdits(archive))
            await SafeHousePlaytest.RequireCapability(game, SafeHouseGadgetTuning.VersionArgument,
                SafeHouseGadgetTuning.Version, GadgetRuntimeRequired, CancellationToken.None);
        await SafeHouseWorldMods.Build(game, plan.Drafts, archive.Manifest, plan.Textures, destination,
            cover: SafeHouseModCover.ReadFrom(archive), scripts: plan.Scripts, assetEntries: archive.Entries,
            nativeWorlds: plan.Snapshots);
        return null;
    }

    private async Task ValidateJetpackPackage()
    {
        var archive = project!;
        jetpackValidationRunning = true;
        lastValidationPassed = null;
        RefreshProjectOverview();
        DirectoryInfo? session = null;
        try
        {
            if (nativeWorldSession is { Ready: true, Dirty: true } && !await SaveNativeWorldEdits()) return;
            if (!ReferenceEquals(project, archive)) return;
            var plan = GetJetpackBuildPlan(archive, activeInstallation);
            session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            await BuildJetpackPackage(plan, Path.Combine(session.FullName, "validation.sly3mod"), session);
            if (!ReferenceEquals(project, archive)) return;
            lastValidationPassed = true;
            LogBuild(T($"Jetpack gecontroleerd · {GameLabel(plan.Game)} · {plan.World.Code} · {plan.Payload}",
                $"Jetpack validation passed · {GameLabel(plan.Game)} · {plan.World.Code} · {plan.Payload}"));
        }
        catch (Exception issue)
        {
            if (ReferenceEquals(project, archive)) lastValidationPassed = false;
            LogBuild(issue.Message, OutputLevel.Error);
        }
        finally
        {
            if (session is not null) SafeHousePlaytest.RemoveSession(session);
            jetpackValidationRunning = false;
            RefreshProjectOverview();
        }
    }

    private async void ExportJetpackMod()
    {
        if (buildingWorldMod || project is not { } archive) return;
        DirectoryInfo? session = null;
        buildingWorldMod = true;
        UpdateWorldEditControls();
        try
        {
            if (nativeWorldSession is { Ready: true, Dirty: true } && !await SaveNativeWorldEdits()) return;
            if (!ReferenceEquals(project, archive)) return;
            var game = activeInstallation;
            _ = GetJetpackBuildPlan(archive, game);
            if (ChooseModExportPath(archive) is not { } destination) return;
            var plan = GetJetpackBuildPlan(archive, game);
            session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            LogBuild(T($"Jetpack bouwen · {GameLabel(plan.Game)} · {plan.World.Code} · {plan.Payload}",
                $"Building Jetpack · {GameLabel(plan.Game)} · {plan.World.Code} · {plan.Payload}"));
            await BuildJetpackPackage(plan, destination, session);
            RecordPackageExport(destination, archive);
            LogBuild(T($"Mod geëxporteerd · {destination}", $"Mod exported · {destination}"));
        }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally
        {
            if (session is not null) SafeHousePlaytest.RemoveSession(session);
            buildingWorldMod = false;
            UpdateWorldEditControls();
        }
    }
}
