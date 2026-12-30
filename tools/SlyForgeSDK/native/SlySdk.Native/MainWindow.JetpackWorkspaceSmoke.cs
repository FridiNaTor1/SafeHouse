using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeJetpackWorkspace(string output)
    {
        Width = 1280;
        Height = 720;
        Run("language-en");
        const string definition = "gadget-definitions/jetpack.json";
        var rigResults = new List<string>();
        foreach (var edition in new[] { "Europe", "USA" })
        {
            var game = installedGames.Single(item => item.Region == edition);
            UseInstallation(game);
            CreateModProject("Outback Survey Jetpack", "SlyForge", ModKinds().Single(template => template.Id == "gadgets"),
                includeHelloWorld: true);
            if (current != "overview" || jetpackOtherTools is not { IsExpanded: false })
                throw new InvalidOperationException("The Jetpack template did not start in its focused project workspace.");
            if (OverviewPane.FindName("BuildTarget") is not TextBlock target
                || !target.Text.Contains(GameLabel(game), StringComparison.Ordinal)
                || !target.Text.Contains("v_ext", StringComparison.Ordinal)
                || OverviewPane.FindName("BuildPayload") is not TextBlock payload
                || !payload.Text.Contains("1 JSON", StringComparison.Ordinal)
                || !payload.Text.Contains("Lua world hook", StringComparison.Ordinal))
                throw new InvalidOperationException("The Jetpack overview did not identify the edition, test world, and actual package payload.");
            await Capture(Path.Combine(output, $"jetpack-overview-{edition}.png"));

            SeedJetpackExample(project!);
            project!.SetText("native/proof.cpp", "int JetpackPackageProof() { return 1; }");
            RefreshProjectOverview();
            if (!payload.Text.Contains("1 GLB", StringComparison.Ordinal)
                || !payload.Text.Contains("3 WAV", StringComparison.Ordinal)
                || !payload.Text.Contains("C++ in .slyn", StringComparison.Ordinal))
                throw new InvalidOperationException("The build summary missed packaged media or described project C++ as an in-game payload.");
            var otherGame = installedGames.Single(item => item.Region != edition);
            if (!project.Regions.SequenceEqual(["Europe", "USA"]) || GetJetpackTarget(project, otherGame).Issue != null)
                throw new InvalidOperationException("The portable Jetpack template should allow either test edition.");
            var restricted = project.Snapshot();
            restricted.Manifest["regions"] = new JsonArray(edition);
            if (GetJetpackTarget(restricted, otherGame).Issue is not { } mismatch
                || !mismatch.Contains("Choose that installation", StringComparison.Ordinal))
                throw new InvalidOperationException("A mismatched game edition passed Jetpack preflight.");
            var empty = ProjectArchive.Create("Empty Jetpack proof", "SlyForge", "");
            try
            {
                _ = DescribeJetpackPayload(empty);
                throw new InvalidOperationException("An empty Jetpack project incorrectly had playable payload.");
            }
            catch (InvalidDataException issue) when (issue.Message.Contains("Add a Jetpack variant", StringComparison.Ordinal)) { }

            Run("scripts");
            if (sourcePath != definition || CodeEditor.IsReadOnly || !CodeEditor.IsVisible || CodeEditor.SyntaxHighlighting is null
                || ScriptStartView.IsVisible || !GadgetSourceSettings.IsVisible || ScriptGraphPane.IsVisible
                || (ProjectTree.SelectedItem as TreeViewItem)?.Tag as string != ScriptFileAction + definition)
                throw new InvalidOperationException("Scripts did not open the actual Jetpack JSON.");

            var authored = JsonNode.Parse(CodeEditor.Text)!.AsObject();
            authored["fuelCapacity"] = 83;
            var json = authored.ToJsonString(new JsonSerializerOptions { WriteIndented = true });
            CodeEditor.Text = json;
            Run("validate");
            await jetpackValidation;
            if (lastValidationPassed != true || SafeHouseGadgetDefinitions.Read(project!)["jetpack"].FuelCapacity != 83)
                throw new InvalidOperationException($"Jetpack JSON validation failed with {game.RuntimePath}. {Status.Text}");
            await Capture(Path.Combine(output, $"jetpack-json-{edition}.png"));
            Run("overview");
            await Capture(Path.Combine(output, $"jetpack-build-target-{edition}.png"));
            Run("scripts");

            var buildPlan = GetJetpackBuildPlan(project!, game);
            var export = Path.Combine(output, $"Jetpack preflight {edition}.sly3mod");
            var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            try
            {
                await BuildJetpackPackage(buildPlan, export, session);
                var testPackage = Path.Combine(session.FullName, "playtest.sly3mod");
                await BuildJetpackPackage(buildPlan, testPackage, session);
                var standard = SafeHousePlaytest.Prepare(PlaytestInstallation(game, false), buildPlan.World, session, buildPlan.Package.Manifest,
                    buildPlan.Textures, testPackage);
                var sandbox = SafeHousePlaytest.Prepare(PlaytestInstallation(game, true), buildPlan.World, session, null,
                    new Dictionary<string, byte[]>(), testWorld: true);
                var floorRuntime = File.Exists(SafeHouseInstallations.GuestRuntimePath) ? SafeHouseInstallations.GuestRuntimePath : game.RuntimePath;
                if (sandbox.FileName != floorRuntime || standard.FileName != game.RuntimePath)
                    throw new InvalidOperationException("The sandbox and regular level launch used the wrong runtime.");
                if (standard.ArgumentList.Contains("--mod-test-world") || !standard.ArgumentList.Contains("--world")
                    || !sandbox.ArgumentList.Contains("--mod-test-world") || sandbox.ArgumentList.Contains("--world"))
                    throw new InvalidOperationException("The selected Playtest mode did not control the native test-world flag.");
                using var package = ZipFile.OpenRead(export);
                var entries = package.Entries.Select(item => item.FullName).ToArray();
                if (entries.Length != 7 || entries.Any(item => item.EndsWith(".cpp", StringComparison.OrdinalIgnoreCase))
                    || package.GetEntry("scripts/main.lua") is not { } luaEntry)
                    throw new InvalidOperationException("The export did not match its manifest, gadget JSON, GLB, WAV, and Lua inputs.");
                using var lua = new StreamReader(luaEntry.Open());
                if (!lua.ReadToEnd().Contains("return \"Hello world\"", StringComparison.Ordinal))
                    throw new InvalidOperationException("The editable Hello world Lua hook did not survive packaging with the Jetpack assets.");
                foreach (var item in package.Entries)
                {
                    using var expected = item.Open();
                    using var actual = File.OpenRead(Path.Combine(session.FullName, "Package", item.FullName));
                    using var expectedBytes = new MemoryStream();
                    using var actualBytes = new MemoryStream();
                    expected.CopyTo(expectedBytes);
                    actual.CopyTo(actualBytes);
                    if (!expectedBytes.ToArray().SequenceEqual(actualBytes.ToArray()))
                        throw new InvalidOperationException($"Playtest and Export produced different data for {item.FullName}.");
                }
            }
            finally { SafeHousePlaytest.RemoveSession(session); }

            CodeEditor.Text = "{";
            Run("overview");
            Run("jetpack-json");
            if (sourcePath != definition || CodeEditor.Text != "{")
                throw new InvalidOperationException("An unfinished JSON edit prevented navigation back to the definition.");
            CodeEditor.Text = json;
            var path = Path.Combine(output, $"Jetpack workspace {edition}.slyn");
            WriteProject(path, false);
            Open(path);
            // Session restore reopens the last document if the project was saved in Scripts.
            if (current != "scripts" || sourcePath != definition ||
                SafeHouseGadgetDefinitions.Read(project!)["jetpack"].FuelCapacity != 83)
                throw new InvalidOperationException($"Expected the saved jetpack definition and fuel. Opened {current} {sourcePath}.");
            ShowJetpackOverview();
            if (current != "overview" || jetpackOtherTools is not { IsExpanded: false })
                throw new InvalidOperationException("Jetpack project overview did not collapse secondary tools.");

            Run("assets");
            if (AssetSource.SelectedIndex != 0 || AssetTiles.Items.OfType<BrowserItem>().Any(item => !item.FromProject))
                throw new InvalidOperationException("The Jetpack project entered the unfiltered game model catalog.");
            if (edition == "Europe") await Capture(Path.Combine(output, "jetpack-project-assets.png"));
            AssetSource.SelectedIndex = 1;
            if (!BrowsingPalMeshes)
                throw new InvalidOperationException("Jetpack could not deliberately open the original game asset library.");
            await OpenJetpackSly();
            if (AssetTiles.SelectedItem is not BrowserItem { Label: "Sly Cooper" } sly || !BrowsingOriginalCharacters)
                throw new InvalidOperationException("The Jetpack workspace did not select Sly’s real game record.");
            if (sly.Actor is null && rigPreview is null && characterIndexes.TryGetValue(game.ManifestPath, out var actorIndex)
                && (await actorIndex).FirstOrDefault(actor => actor.Identity == sly.CatalogTarget && actor.Group == "jt") is { } actor
                && SafeHouseCharacterPreview.CachePath(Local, game, actor) == sly.Value)
            {
                using var stream = File.OpenRead(sly.Value);
                if (GltfRig.Read(stream) is not null || SceneVisual.Content?.Bounds.IsEmpty != false || !SceneWorkspace.IsVisible
                    || !InspectorDetails.Text.Contains("Static pose", StringComparison.Ordinal)
                    || RigFlag.IsChecked == true || RigPanel.IsVisible || RigTimeline.IsVisible || RigLines.Points.Count != 0
                    || rigAnimationSource is not null || rigAnimationPose is not null || rigAnimationClip is not null)
                    throw new InvalidOperationException($"{edition} static pose is missing, incorrectly labelled or retaining a previous rig.");
                rigResults.Add($"{edition}: verified native static pose for {actor.Identity}, no skeleton or clips in cache");
            }
            else if (sly.Actor is null)
            {
                if (SceneVisual.Content?.Bounds.IsEmpty != false || rigPreview is not { Joints.Length: > 0 }
                    || RigFlag.IsChecked != true || (rigPreview.Clips.Length > 0 && RigClipChoices.SelectedIndex < 1))
                    throw new InvalidOperationException($"{edition} local rig failed for {sly.Value}. Joints {rigPreview?.Joints.Length}, clips {rigPreview?.Clips.Length}, selected {RigClipChoices.SelectedIndex}.");
                rigResults.Add($"{edition}: {rigPreview.Joints.Length} joints, {rigPreview.Clips.Length} clips");
            }
            else
            {
                if (!CharacterSourcePreview.IsVisible || SceneVisual.Content is not null)
                    throw new InvalidOperationException("A source-only Sly record was not identified accurately.");
                rigResults.Add($"{edition}: original Sly source record, no local 3D export");
            }
            await Capture(Path.Combine(output, $"jetpack-sly-{edition}.png"));
            if (edition == "Europe")
            {
                Run("platform-mode");
                Run("help-gadget-runtime");
                if (!HandbookView.IsVisible || firstHandbookExample?.Contains(JetpackRuntimeSource.RequiredToken, StringComparison.Ordinal) != true
                    || !HelpSource("GadgetRuntime").Contains("void sly3::ApplyGadgetMotion(", StringComparison.Ordinal))
                    throw new InvalidOperationException("The read-only runtime reference did not show the actual Jetpack C++ source.");
                await Capture(Path.Combine(output, "jetpack-runtime-reference.png"));
                Run("platform-mode");
            }
        }

        StartProject("Existing blank project", "SlyForge", demo: false, includeSourceExamples: false);
        Run("scripts");
        if (IsJetpackProject || !ScriptStartView.IsVisible || ScriptGadgetSettings.IsVisible || !ScriptStarter.IsVisible)
            throw new InvalidOperationException("A regular project lost its ordinary script starter.");
        Run("assets");
        if (AssetSource.SelectedIndex != 1)
            throw new InvalidOperationException("A regular project’s game asset default changed.");
        OutputPane.Clear();
        OpenLuaModStarter();
        if (SuggestedGameplayWorld(activeInstallation!)?.Code != "v_ext")
            throw new InvalidOperationException("A Lua-only mod did not get a starting gameplay world.");
        var gameWithLevel = activeInstallation!;
        var gameplayLevel = gameWithLevel.Worlds.Single(item => item.Code == "v_ext");
        Show("overview");
        DisplayWorld(gameWithLevel.Worlds.Single(item => item.Code == "dvd_menu"));
        if (DefaultModPlaytestWorld(gameWithLevel) != gameplayLevel)
            throw new InvalidOperationException("The selected non-gameplay menu prevented the default Lua playtest from reaching the game.");
        worldEdits.Add(new SafeHouseWorldMods.Draft(gameWithLevel.Region, gameplayLevel.Record,
            Move: new SafeHouseWorldEditing.Move(30844, 1, 0, 0)));
        if (PreferFreeRoam || DefaultModPlaytestWorld(gameWithLevel) != gameplayLevel)
            throw new InvalidOperationException("A world edit must keep the authored level start even after browsing a menu.");
        Run("playtest-test-world");
        if (playtestRunning || OutputPane.FindName("BuildTab") is not RadioButton { IsChecked: true }
            || OutputPane.FindName("ErrorsTab") is not RadioButton { Content: "Errors (1)" })
            throw new InvalidOperationException("Test World did not visibly direct the project with a level edit to normal Playtest.");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        File.WriteAllText(Path.Combine(output, "jetpack-workspace-pass.txt"),
            $"PASS · focused project open/reopen · actual editable JSON · unfinished JSON navigation · project asset default · ordinary project regression · PAL and USA preflight · identical Playtest and Export payloads\n{string.Join("\n", rigResults)}");
    }
}
