using System.Diagnostics;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool playtestRunning;

    private void UpdatePlaytestControls()
    {
        UpdateExportControl();
        GameToolbarLabel.Text = playtestRunning ? T("Test loopt", "Playtest running") : "Playtest (F5)";
        GameToolbarButton.IsEnabled = !playtestRunning;
        ToolTipService.SetShowOnDisabled(GameToolbarButton, true);
        GameToolbarButton.ToolTip = playtestRunning
            ? T("Sluit het gamevenster om een nieuwe test te starten.", "Close the game window to start a new playtest.")
            : activeInstallation is { } game && File.Exists(game.RuntimePath)
                ? $"{GameLabel(game)} · {PlaytestTarget(CurrentPlaytestWorld)}\n{PlaytestChanges(game)}"
                : T("Koppel een SafeHouse-installatie op het startscherm.", "Connect a SafeHouse installation on the welcome screen.");
    }

    private string PlaytestChanges(SafeHouseInstallations.Installation game)
    {
        var worlds = worldEdits.Count(edit => edit.Region == game.Region) + SafeHouseNativeWorldProject.Count(project, game);
        var scripts = project is { } archive
            ? SafeHouseSpliceScripts.Changed(archive).Count(edit => edit.Origin.Region == game.Region) : 0;
        if (HasLuaMod) return T($"Lua-wereldhook · {worlds} wereldwijzigingen · {scripts} Splice · {textureMappings.Count} textures",
            $"Lua world hook · {worlds} world edits · {scripts} Splice · {textureMappings.Count} textures");
        return worlds > 0 || scripts > 0 || textureMappings.Count > 0
            ? T($"{worlds} wereldwijzigingen · {scripts} Splice · {textureMappings.Count} texturevervangingen",
                $"{worlds} world edits · {scripts} Splice · {textureMappings.Count} texture replacements")
            : T("Start het originele spel in een apart testprofiel.", "Start the original game in a separate test profile.");
    }

    private void UpdateExportControl()
    {
        bool nativeMod = HasLuaMod || worldEdits.Count > 0 || HasSpliceEdits || textureMappings.Count > 0
            || SafeHouseNativeWorldProject.HasSaved(project);
        ExportActionLabel.Text = nativeMod ? T("Exporteer mod", "Export mod")
            : T("Deel project", "Share project");
        ExportActionButton.IsEnabled = project is not null && !buildingLuaMod;
        ExportActionButton.ToolTip = nativeMod
            ? T("Bouw de speelbare wijzigingen voor je actieve SafeHouse-installatie.", "Build playable changes for your active SafeHouse installation.")
            : T("Deel de bewerkbare SDK-bron, inclusief scène, modellen en scripts.", "Share editable SDK sources, including your scene, models and scripts.");
    }

    private string PlaytestTarget(SafeHouseInstallations.World? world) =>
        world?.Code ?? T("Start van de game", "Game boot");

    private async void StartPlaytest()
    {
        if (playtestRunning) return;
        if (activeInstallation is not { } game || !File.Exists(game.RuntimePath))
        {
            LogBuild(T("Playtest vereist een SafeHouse-runtime. Koppel de installatie op het startscherm.",
                "Playtest requires a SafeHouse runtime. Connect the installation on the welcome screen."), OutputLevel.Warning);
            return;
        }

        var world = CurrentPlaytestWorld;
        DirectoryInfo? session = null;
        playtestRunning = true;
        UpdatePlaytestControls();
        try
        {
            if (nativeWorldSession is { Ready: true, Dirty: true } && !await SaveNativeWorldEdits()) return;
            var replacements = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
            JsonObject? manifest = null;
            var luaProject = HasLuaMod ? project : null;
            var drafts = worldEdits.Where(draft => draft.Region == game.Region).ToArray();
            var scripts = project is { } source ? SafeHouseSpliceScripts.Changed(source) : [];
            if (project is { } archive && (luaProject is not null || textureMappings.Count > 0 || worldEdits.Count > 0 || scripts.Length > 0
                || SafeHouseNativeWorldProject.HasSaved(archive)))
            {
                if (!archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
                    throw new InvalidOperationException(T(
                        $"Dit modproject is voor {string.Join(", ", archive.Regions)}. Kies die installatie op het startscherm.",
                        $"This mod project targets {string.Join(", ", archive.Regions)}. Select that installation on the welcome screen."));

                manifest = (JsonObject)archive.Manifest.DeepClone();
                replacements = GetTextureReplacements(archive);
            }
            var snapshots = project is { } native ? SafeHouseNativeWorldProject.Read(native, game) : [];
            var worldChangeCount = drafts.Length + snapshots.Length;

            session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            string? worldArchive = null;
            if (luaProject is not null)
            {
                LogBuild(T("Lua-mod bouwen voor Playtest…", "Building Lua mod for Playtest…"));
                await SafeHouseLuaMods.RequireRuntime(game, LuaRuntimeRequired);
                worldArchive = Path.Combine(session.FullName, "lua-playtest.sly3mod");
                await SafeHouseLuaMods.Build(luaProject, game, drafts, replacements, worldArchive, scripts: scripts, nativeWorlds: snapshots);
            }
            else if (worldChangeCount > 0 || scripts.Length > 0)
            {
                worldArchive = Path.Combine(session.FullName, "world-playtest.sly3mod");
                LogBuild(T("Wereldmod bouwen voor Playtest…", "Building world mod for Playtest…"));
                await SafeHouseWorldMods.Build(game, drafts, manifest!, replacements, worldArchive,
                    scripts: scripts, assetEntries: project!.Entries, nativeWorlds: snapshots);
            }
            var start = await Task.Run(() => SafeHousePlaytest.Prepare(game, world, session, manifest, replacements, worldArchive));
            using var process = Process.Start(start) ?? throw new InvalidOperationException(T(
                "De SafeHouse-runtime kon niet starten.", "The SafeHouse runtime could not start."));
            LogBuild(luaProject is not null
                ? T($"Playtest gestart · {GameLabel(game)} · {PlaytestTarget(world)} · Lua-mod",
                    $"Playtest started · {GameLabel(game)} · {PlaytestTarget(world)} · Lua mod")
                : worldChangeCount > 0 || scripts.Length > 0 ? T(
                $"Playtest gestart · {GameLabel(game)} · {PlaytestTarget(world)} · {worldChangeCount} wereldwijzigingen · {scripts.Length} Splice · {replacements.Count} textures",
                $"Playtest started · {GameLabel(game)} · {PlaytestTarget(world)} · {worldChangeCount} world edits · {scripts.Length} Splice · {replacements.Count} textures")
                : replacements.Count == 0
                ? T($"Playtest gestart · {GameLabel(game)} · {PlaytestTarget(world)} · originele gamebestanden",
                    $"Playtest started · {GameLabel(game)} · {PlaytestTarget(world)} · original game files")
                : T($"Playtest gestart · {GameLabel(game)} · {PlaytestTarget(world)} · {replacements.Count} texturevervangingen",
                    $"Playtest started · {GameLabel(game)} · {PlaytestTarget(world)} · {replacements.Count} texture replacements"));
            var output = SafeHousePlaytest.ReadOutput(process.StandardOutput, line => QueueLuaRuntimeOutput(luaProject, line));
            var error = SafeHousePlaytest.ReadOutput(process.StandardError, line => QueueLuaRuntimeOutput(luaProject, line));
            await Task.WhenAll(process.WaitForExitAsync(), output, error);
            var outputLines = await output;
            var errorLines = await error;
            foreach (var line in outputLines.Concat(errorLines).Where(line => !IsLuaRuntimeOutput(line)))
                OutputPane.Append(line, RuntimeOutputLevel(line), build: true);
            var exitCode = process.ExitCode;
            if (exitCode == 0)
                LogBuild(T("Playtest afgesloten.", "Playtest closed."));
            else
            {
                var details = errorLines.LastOrDefault() ?? outputLines.LastOrDefault();
                LogBuild(T($"Playtest gestopt met code {exitCode}.", $"Playtest stopped with code {exitCode}.")
                    + (details is null ? "" : $" · {details}"), OutputLevel.Error);
            }
        }
        catch (Exception issue)
        {
            LogBuild(issue.Message, OutputLevel.Error);
        }
        finally
        {
            if (session is not null)
                await Task.Run(() => SafeHousePlaytest.RemoveSession(session));
            playtestRunning = false;
            UpdatePlaytestControls();
        }
    }

    private static OutputLevel RuntimeOutputLevel(string line)
    {
        if (line.StartsWith("warning:", StringComparison.OrdinalIgnoreCase) || line.StartsWith("[warning]", StringComparison.OrdinalIgnoreCase))
            return OutputLevel.Warning;
        return line.StartsWith("error:", StringComparison.OrdinalIgnoreCase) || line.StartsWith("[error]", StringComparison.OrdinalIgnoreCase)
            ? OutputLevel.Error : OutputLevel.Info;
    }
}
