using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeOriginalSplice(string output, string executable, string installations, bool symbolsOnly = false)
    {
        Run("language-en");
        foreach (var edition in new[] { "pal", "usa" })
        {
            var manifest = Path.Combine(installations, $"sly3-{edition}", "extraction_manifest.json");
            if (edition == "usa" && !File.Exists(manifest)) continue;
            var game = SafeHouseInstallations.Parse(manifest, executable);
            var world = game.Worlds.Single(item => item.Code == "v_ext");
            UseInstallation(game);
            StartProject($"Splice {edition}", "SlyForge", demo: false);
            Show("worlds");
            OpenWorldSelection(world);
            CancelWorldRender();
            await worldIndexTask;
            ShowWorldTab(map: false);
            var index = openWorld ?? throw new InvalidOperationException("The selected world index did not load.");
            if (symbolsOnly)
            {
                await CheckOriginalSpliceSymbols(output, edition, index.Groups.Single(item => item.Name == "doberman_guard"));
                continue;
            }
            var group = index.Groups.Single(item => item.Name == "bullet_webcam" && item.ScriptsPart.Length > 0);
            var installedScript = Path.Combine(game.DataDirectory, group.ScriptsPart);
            var originalHash = SHA256.HashData(File.ReadAllBytes(installedScript));
            WorldGroups.SelectedItem = group;
            if (!WorldOpenSplice.IsEnabled) throw new InvalidOperationException("A real Splice group did not enable the world action.");
            await Capture(Path.Combine(output, $"splice-{edition}-world-group.png"));
            var levelScripts = activeLevelScripts ?? throw new InvalidOperationException("The level Explorer has no Scripts section.");
            levelScripts.IsSelected = true;
            await WaitForScriptPanel(() => activeLevelScripts?.Items.OfType<TreeViewItem>().Any(item =>
                item.ToolTip is string tip && tip.Contains(group.ScriptsPart, StringComparison.Ordinal)) == true,
                12, "Original Splice sources did not populate in the level Explorer.");
            var scriptNode = activeLevelScripts!.Items.OfType<TreeViewItem>().Single(item =>
                item.ToolTip is string tip && tip.Contains(group.ScriptsPart, StringComparison.Ordinal));
            scriptNode.RaiseEvent(new MouseButtonEventArgs(Mouse.PrimaryDevice, 0, MouseButton.Left)
            {
                RoutedEvent = Control.MouseDoubleClickEvent
            });
            if (!IsSpliceDocument || SpliceCheckButton.Visibility != Visibility.Visible || CodeSourceLanguage.Text != "Splice · Sly 3")
                throw new InvalidOperationException($"The original group's Splice project copy did not open: {Status.Text}");
            var path = sourcePath!;
            var archive = project!;
            var origin = SafeHouseSpliceScripts.Origins(archive).Single();
            if (origin.PartPath != group.ScriptsPart || HasSpliceEdits)
                throw new InvalidOperationException("An unchanged copy was incorrectly made into a runtime overlay.");
            var source = CodeEditor.Text;
            var invalid = await Task.Run(() => SafeHouseSpliceScripts.Check(game,
                [new SafeHouseSpliceScripts.Draft(origin, source.Replace("(debug-info 0)", "(debug-info 2)", StringComparison.Ordinal))]));
            if (invalid.Problems.All(problem => !problem.Error || problem.Line < 1))
                throw new InvalidOperationException("Invalid Splice did not return a localizable native diagnostic with a source line.");

            var changed = source.Replace("1.0))))))", "2.0))))))", StringComparison.Ordinal);
            if (changed == source) throw new InvalidOperationException("The installed Splice fixture no longer has the reference literal.");
            CodeEditor.Text = changed;
            var saved = Path.Combine(output, $"splice-{edition}.slyn");
            WriteProject(saved, export: false);
            Open(saved);
            OpenText(path);
            if (CodeEditor.Text != changed || project is not { } reopened
                || SafeHouseSpliceScripts.Changed(reopened).Single().Origin != origin)
                throw new InvalidOperationException("The editable original Splice source or origin was lost in the .slyn round-trip.");
            Width = 1280;
            Height = 820;
            await Capture(Path.Combine(output, $"splice-{edition}.png"));

            var package = Path.Combine(output, $"splice-{edition}.sly3mod");
            const string textureName = "128x128_000daebd420aebeb.png";
            if (edition == "pal")
            {
                var testTexture = Path.Combine(game.DataDirectory, "Textures", textureName);
                reopened.SetText(SafeHouseLuaMods.ProjectSource, SafeHouseLuaMods.StarterSource);
                await SafeHouseLuaMods.Build(reopened, game, [new SafeHouseWorldMods.Draft(game.Region, world.Record, new(30844, 125, 0, 0))],
                    new Dictionary<string, byte[]> { [textureName] = File.ReadAllBytes(testTexture) }, package);
            }
            else
                await SafeHouseWorldMods.Build(game, [], reopened.Manifest, new Dictionary<string, byte[]>(), package,
                    scripts: SafeHouseSpliceScripts.Changed(reopened), assetEntries: reopened.Entries);
            using (var zip = ZipFile.OpenRead(package))
            using (var info = JsonDocument.Parse(zip.GetEntry("mod.json")!.Open()))
            {
                var sources = info.RootElement.GetProperty("worlds");
                if (sources.GetArrayLength() != 1 || sources[0].GetProperty("fnv64").GetString() != origin.WorldHash
                    || zip.GetEntry("files/" + origin.PartPath) is null)
                    throw new InvalidOperationException("The package did not include exactly one matching world target and its native Splice overlay.");
                if (edition == "pal" && (zip.GetEntry("scripts/main.lua") is null
                    || zip.GetEntry("files/Textures/" + textureName) is null
                    || !zip.Entries.Any(entry => entry.FullName.EndsWith("/Objects.bin", StringComparison.Ordinal))))
                    throw new InvalidOperationException("The combined export dropped Lua, textures, or world object changes.");
            }
            var logs = await UnpackEditedSplice(game, world, package);
            if (!SHA256.HashData(File.ReadAllBytes(installedScript)).AsSpan().SequenceEqual(originalHash))
                throw new InvalidOperationException("The installation's original Splice source changed.");
            File.WriteAllText(Path.Combine(output, $"splice-{edition}-pass.txt"),
                $"PASS {game.Region} · original group opened · native syntax error line · .slyn round-trip · combined native world target · compiled value 2.0 · original SHA-256 {Convert.ToHexString(originalHash)}\n{logs}");
        }
    }

    private async Task CheckOriginalSpliceSymbols(string output, string edition, SafeHouseWorldBridge.Group guardGroup)
    {
        WorldGroups.SelectedItem = guardGroup;
        OpenWorldSplice(WorldOpenSplice, new RoutedEventArgs());
        if (SpliceContext.Visibility != Visibility.Visible || !SpliceLevel.IsEnabled
            || BrowserDock.Visibility != Visibility.Collapsed || !SpliceScope.Text.Contains("v_ext"))
            throw new InvalidOperationException("The level context or Splice search layout is missing.");
        GuestSearchButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (BrowserDock.Visibility != Visibility.Visible) throw new InvalidOperationException("Search did not open.");
        GuestSearchButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var state = SpliceState.Text;
        var source = CodeEditor.Text;
        CodeEditor.AppendText("\n; Temporary test\n");
        UpdateSpliceEditorControl();
        if (state == SpliceState.Text) throw new InvalidOperationException("Missing Splice change indicator.");
        SpliceOriginal.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (spliceComparison?.Content is not DockPanel dock ||
            dock.Children.OfType<ICSharpCode.AvalonEdit.TextEditor>().Single() is not { IsReadOnly: true } copy || copy.Text != source)
            throw new InvalidOperationException("The original is missing or not protected.");
        spliceComparison.Close();
        CodeEditor.Undo();
        UpdateSpliceEditorControl();
        if (state != SpliceState.Text || CodeEditor.Text != source) throw new InvalidOperationException("Original not restored.");
        SymbolQuery.Text = "Module 18";
        if (SymbolRows.Items.OfType<CodeSymbol>().SingleOrDefault(item => item.Native is { Module: 18, Symbol: null })
            is not { Line: 440 } module)
            throw new InvalidOperationException("Splice Symbol Browser did not index original Doberman module 18 at line 440.");
        SymbolRows.SelectedItem = module;
        if (CodeEditor.Document.GetLocation(CodeEditor.CaretOffset).Line != 440 || SymbolReferences.Items.Count != 2)
            throw new InvalidOperationException("The original module must jump to its source and list its two definitions.");

        SymbolQuery.Text = "sym1290";
        if (SymbolRows.Items.Count != 1 || SymbolRows.Items[0] is not CodeSymbol { Line: 29 } definition)
            throw new InvalidOperationException("The installed Doberman script definition for sym1290 was not found.");
        SymbolRows.SelectedItem = definition;
        if (!CodeEditor.Document.GetText(CodeEditor.CaretOffset, 7).Equals("sym1290", StringComparison.Ordinal)
            || SymbolReferences.Items.Count != 2)
            throw new InvalidOperationException("The Splice definition must jump to the token and list its two original occurrences.");
        SymbolReferences.SelectedIndex = 0;
        if (CodeEditor.Document.GetLocation(CodeEditor.CaretOffset).Line != 30
            || !CodeEditor.Document.GetText(CodeEditor.CaretOffset, 7).Equals("sym1290", StringComparison.Ordinal))
            throw new InvalidOperationException("The first original same-module occurrence did not jump to the exact token.");

        Width = 1280;
        Height = 820;
        await Capture(Path.Combine(output, $"splice-{edition}-symbols.png"));
        SpliceLevel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await worldIndexTask;
        if (current != "worlds" || WorldGroups.SelectedItem is not SafeHouseWorldBridge.Group selected || selected.Index != guardGroup.Index)
            throw new InvalidOperationException("The source group did not reopen.");
        var index = SpliceSourceIndex.Read("""
            (debug-info 1)
            (module 0 ((@(0 0 0 0 0 0 0) define @(0 0 0 0 0 0 0) sym9 sym9)
                       (quote (define sym83 sym9)))) ; sym9
            (module 1 ((define sym9 "sym9")))
            """);
        var indexedDefinition = index.Entries.Single(entry => entry.Module == 0 && entry.Symbol == 9);
        if (index.Entries.Any(entry => entry.Symbol == 83) || index.Locations(indexedDefinition).Count() != 2)
            throw new InvalidOperationException("The source index treated metadata, comments, quoted definitions or another module as local code.");
        File.WriteAllText(Path.Combine(output, $"splice-{edition}-symbols-pass.txt"),
            "PASS v_ext / Doberman Guard · module 18 at line 440 (2 definitions) · define sym1290 at line 29 (2 occurrences) · exact navigation to line 30.");
        SymbolQuery.Clear();
    }

    private static async Task<string> UnpackEditedSplice(SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, string package)
    {
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var copy = Path.Combine(session.FullName, "splice.sly3mod");
            File.Copy(package, copy);
            var unpack = Path.Combine(session.FullName, "unpacked");
            var start = SafeHousePlaytest.Prepare(game, null, session, null, new Dictionary<string, byte[]>(), copy);
            start.ArgumentList.Add("--world-unpack");
            start.ArgumentList.Add(world.Record.ToString(System.Globalization.CultureInfo.InvariantCulture));
            start.ArgumentList.Add(unpack);
            using var process = Process.Start(start) ?? throw new InvalidOperationException("The original-world unpack check could not start.");
            var output = process.StandardOutput.ReadToEndAsync();
            var errors = process.StandardError.ReadToEndAsync();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
            try { await process.WaitForExitAsync(timeout.Token); }
            catch (OperationCanceledException)
            {
                if (!process.HasExited) process.Kill(entireProcessTree: true);
                await process.WaitForExitAsync();
                throw new TimeoutException("SafeHouse did not unpack the staged native world.");
            }
            var logs = await output + await errors;
            var script = process.ExitCode == 0 ? Directory.EnumerateFiles(unpack, "Scripts.splice", SearchOption.AllDirectories)
                .SingleOrDefault(file => Path.GetFileName(Path.GetDirectoryName(file))?.EndsWith("bullet_webcam", StringComparison.Ordinal) == true) : null;
            if (script is null || !File.ReadAllText(script).Contains("2.0))))))", StringComparison.Ordinal))
                throw new InvalidOperationException($"The native unpack did not read and compile the modified Splice part. {logs}");
            return logs;
        }
        finally { SafeHousePlaytest.RemoveSession(session); }
    }
}
