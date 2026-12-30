using System.IO;
using System.IO.Compression;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeProjectCreation(string output)
    {
        Run("language-en");
        var kinds = ModKinds();
        if (kinds[0].Id != "custom" || !kinds.Select(kind => kind.Id).ToHashSet().SetEquals(
                ["custom", "world", "textures", "ship", "lighting", "water", "replace-model", "hud", "lua", "characters",
                    "missions", "model-project", "material-preview", "stock-gadget", "gadgets", "player-model", "rc-vehicle"]))
            throw new InvalidOperationException("The expanded project dialog lost a current category.");
        await OpenGroupedDialog();
        CreateModProject("Quick mod", "SlyForge", kinds[0]);
        Run("scripts");
        if (current != "scripts" || scene.Count != 0 || ProjectScriptPaths().Length != 0
            || !NewSourceButton.IsVisible || !CodeEditor.IsReadOnly)
            throw new InvalidOperationException("A Custom project did not open an empty, actionable script workspace.");

        var root = (TreeViewItem)ProjectTree.Items[0];
        var menu = root.Items.OfType<TreeViewItem>().Select(item => item.ContextMenu).Single(item => item is not null)!;
        if (menu.Items.Count < 6 || (menu.Items[0] as MenuItem)?.Header?.ToString() != "New Lua source…"
            || (menu.Items[2] as MenuItem)?.Header?.ToString() != "New C++ source…")
            throw new InvalidOperationException("The Scripts folder is missing its source-creation actions.");
        await CreateWithMenu((MenuItem)menu.Items[0], "Canal.lua");
        await CreateWithMenu((MenuItem)menu.Items[2], "CanalNative.cpp");
        if (sourcePath != "native/CanalNative.cpp" || CodeEditor.SyntaxHighlighting is null
            || !project!.Entries.ContainsKey("scripts/Canal.lua"))
            throw new InvalidOperationException("Lua and C++ source did not open with valid project paths and C++ coloring.");
        CodeEditor.Text = "constexpr int kVeniceRecord = 3;\n";
        Validate();
        if (lastValidationPassed != true) throw new InvalidOperationException("Validation interpreted C++ source as JSON.");
        await Capture(Path.Combine(output, "cpp-source.png"));
        var projectFile = Path.Combine(output, "Quick Mod.slyn");
        WriteProject(projectFile, false);
        Open(projectFile);
        if (project?.Category != "custom" || project.ReadText("native/CanalNative.cpp") != "constexpr int kVeniceRecord = 3;\n")
            throw new InvalidOperationException("The portable project lost the custom category or C++ text.");

        CreateModProject("Quick Venice", "SlyForge", kinds.Single(kind => kind.Id == "lua"));
        var package = Path.Combine(output, "Quick Venice.sly3mod");
        await SafeHouseLuaMods.Build(project!, activeInstallation, [], new Dictionary<string, byte[]>(), package);
        using var zip = ZipFile.OpenRead(package);
        using var manifest = zip.GetEntry("mod.json")!.Open();
        if (JsonNode.Parse(manifest)?["category"]?.GetValue<string>() != "lua" || zip.GetEntry("scripts/main.lua") is null)
            throw new InvalidOperationException("The Lua mod starter and its category did not reach the playable export.");
        CreateModProject("HUD workshop", "SlyForge", kinds.Single(kind => kind.Id == "hud"));
        if (current != "scripts" || project?.Category != "hud" || !ScriptHudPreset.IsVisible || HasLuaMod)
            throw new InvalidOperationException("The HUD wizard did not open the no-code form entry point on a blank project.");
        CreateModProject("Custom model workshop", "SlyForge", kinds.Single(kind => kind.Id == "model-project"));
        if (current != "assets" || AssetSource.SelectedIndex != 0 || !GalleryImport.IsVisible || project?.Category != "model-project")
            throw new InvalidOperationException("The GLB project did not open the editable asset workspace with Import GLB available.");
        await CheckProjectBuildOverview();
        CreateModProject("Material study", "SlyForge", kinds.Single(kind => kind.Id == "material-preview"));
        if (current != "assets" || MaterialSwatches.Items.Count != 6 || !SurfaceTools.IsVisible ||
            MaterialSwatches.SelectedItem is not MaterialSwatch { Index: int material, HasUv: true, Albedo: not null } ||
            AssetTiles.SelectedItem is not BrowserItem { FromProject: true } item || !CanEditModelBuilderAsset(item.Value) || HasLuaMod)
            throw new InvalidOperationException("Rendering template must select an editable textured project mesh without a script.");
        await Capture(Path.Combine(output, "new-material.png"));
        var changed = ApplyMaterial(item, material, Colors.Coral, null);
        if (AssetTiles.SelectedItem is not BrowserItem edited) throw new InvalidOperationException("Lost model selection.");
        var replacement = CreateBeginnerTilePng();
        ApplyMaterial(edited, material, null, replacement);
        var fileName = Path.Combine(output, "material-test.slyn");
        WriteProject(fileName, false);
        var check = ProjectArchive.Load(fileName);
        if (check.Category != "material-preview" ||
            GltfModels.Read(check.Entries[changed]).First(part => part.MaterialIndex == material).Color != Colors.Coral)
            throw new InvalidOperationException("The selected material color did not survive a .slyn round-trip.");
        var builder = ModelBuilderDocument.Read(check.Entries[ModelBuilderSourcePath(changed)]);
        if (builder.Parts[material].Hex != "#FF7F50" || builder.Parts[material].Png is not { } pixels ||
            !pixels.AsSpan().SequenceEqual(replacement) || builder.ArtifactSha256 != ArtifactHash(check.Entries[changed]) ||
            !builder.BuildGlb().AsSpan().SequenceEqual(check.Entries[changed]))
            throw new InvalidOperationException("Model Builder no longer reproduces the edited GLB.");
        var initialGame = activeInstallation;
        var checkedRegions = new List<string>();
        var ship = kinds.Single(kind => kind.Id == "ship");
        foreach (var game in installedGames.Where(game => game.Worlds.Any(world => world.Code == PiratesSeaWorld)))
        {
            UseInstallation(game);
            CreateModProject("Pirates workshop", "SlyForge", ship);
            if (current != "worlds" || activeWorld is not { Code: PiratesSeaWorld, Record: 32 } || CurrentPlaytestWorld != activeWorld
                || WorldObjectQuery.Text != "44989" || project?.Category != ship.Id || !project.Regions.Contains(game.Region))
                throw new InvalidOperationException($"The {game.Region} ship starter did not select the original Pirates world and galleon.");
            var file = Path.Combine(output, $"pirates-ship-{game.Region}.slyn");
            WriteProject(file, false);
            if (ProjectArchive.Load(file).Category != ship.Id)
                throw new InvalidOperationException($"The {game.Region} ship starter category was not persisted.");
            await CheckWorldStarter("lighting", "o_cave_a", 33726, 0x04, "world-lighting");
            await CheckWorldStarter("water", "o_ext", game.Region == "USA" ? 130127 : 130133, 0x65, "world-water");
            await CheckWorldStarter("replace-model", "v_ext", game.Region == "USA" ? 137899 : 137905, 0x2F);
            checkedRegions.Add(game.Region);
        }
        activeInstallation = null;
        ResetWorldSelection();
        CreateModProject("Pirates without extraction", "SlyForge", ship);
        if (current != "worlds" || activeWorld is not null || project?.Category != ship.Id)
            throw new InvalidOperationException("The ship starter without a game must leave the worlds workspace open.");
        if (initialGame is not null) UseInstallation(initialGame);
        File.WriteAllText(Path.Combine(output, "project-creation-pass.txt"),
            $"PASS · {kinds.Length} visible/responsive project options · empty Custom · Scripts context menu and portable Lua/C++ · playable Lua starter package · no-code HUD · GLB project · Pirates, Cave light, Water and Model replacement targets ({string.Join(", ", checkedRegions)}) · no-installation fallback");

        async Task CheckProjectBuildOverview()
        {
            var model = BeginnerHarborDoor();
            var asset = CommitBuilderModel(model, model.BuildGlb());
            var source = project!;
            source.SetText("native/CanalNative.cpp", "constexpr int kVeniceRecord = 3;\n");
            source.SetText("data/Mission.json", "{ \"draft\": true }");
            Run("overview");
            if (!Text("BuildTarget").Contains(".slyn", StringComparison.Ordinal)
                || !Text("BuildSource").Contains("GLB", StringComparison.Ordinal)
                || !Text("BuildSource").Contains("Mission", StringComparison.Ordinal)
                || !Text("BuildSource").Contains("C++", StringComparison.Ordinal))
                throw new InvalidOperationException("The source-only project build overview did not distinguish its GLB, mission and C++ source.");
            await Capture(Path.Combine(output, "build-overview-source-only.png"));

            source.SetText(SafeHouseLuaMods.ProjectSource, SafeHouseLuaMods.HelloWorldSource);
            RefreshProjectOverview();
            if (!Text("BuildTarget").Contains(".sly3mod", StringComparison.Ordinal)
                || ExportActionLabel.Text != "Export mod"
                || !Text("BuildPayload").Contains("Hello world", StringComparison.Ordinal)
                || !Text("BuildSource").Contains("GLB", StringComparison.Ordinal))
                throw new InvalidOperationException("The Hello world package overview did not distinguish the playable Lua hook from its unattached model.");
            await Capture(Path.Combine(output, "build-overview-hello-world.png"));
            var linkedGame = activeInstallation;
            activeInstallation = null;
            RefreshProjectOverview();
            if (OverviewPane.FindName("ExportAction") is not Button { IsEnabled: true }
                || OverviewPane.FindName("PlaytestAction") is not Button { IsEnabled: true } choose
                || !Equals(choose.Content, ChooseGameFilesLabel) || !Equals(choose.ToolTip, ChooseGameFilesTip)
                || Text("BuildIssue").Length != 0)
                throw new InvalidOperationException("Offline Lua must allow export and offer game selection for F5.");
            activeInstallation = linkedGame;

            if (activeInstallation is { } game && File.Exists(game.RuntimePath)
                && File.Exists(Path.Combine(AppContext.BaseDirectory, "SlySafeHouseBridge.dll"))
                && game.Worlds.FirstOrDefault(world => world.Code == "v_ext") is { } world)
            {
                var bouncer = SafeHouseWorldBridge.ReadWorld(game.DataDirectory, world.Record).Groups
                    .Single(group => group.DisplayName == "v_bouncer").Objects.First(item => item.ClassId == 0x5E);
                worldEdits.Add(new SafeHouseWorldMods.Draft(game.Region, world.Record,
                    Move: new SafeHouseWorldEditing.Move(bouncer.Oid, 125, 0, 0, bouncer.ClassName)));
                RefreshProjectOverview();
                if (!Text("BuildPayload").Contains("v_ext", StringComparison.Ordinal)
                    || !Text("BuildPayload").Contains("Hello world", StringComparison.Ordinal))
                    throw new InvalidOperationException("The build overview did not include both the native world edit and its Lua hook.");
                await Capture(Path.Combine(output, "build-overview-native.png"));
                var destination = Path.Combine(output, "Build Overview Mixed.sly3mod");
                await SafeHouseLuaMods.Build(source, game, worldEdits.ToArray(), new Dictionary<string, byte[]>(), destination);
                using var built = ZipFile.OpenRead(destination);
                using var metadata = built.GetEntry("mod.json")!.Open();
                var edition = JsonNode.Parse(metadata)?["regions"]?[0]?.GetValue<string>();
                if (edition != game.Region || built.GetEntry("scripts/main.lua") is null
                    || !built.Entries.Any(entry => entry.FullName.StartsWith("files/Worlds/v_ext/", StringComparison.Ordinal))
                    || built.GetEntry(asset) is not null || built.Entries.Any(entry =>
                        entry.FullName.EndsWith(".cpp", StringComparison.OrdinalIgnoreCase)
                        || entry.FullName.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)
                        || entry.FullName.EndsWith("Mission.json", StringComparison.OrdinalIgnoreCase)))
                    throw new InvalidOperationException("The actual Lua and native mixed export disagreed with the overview.");
                File.WriteAllLines(Path.Combine(output, "build-overview-pass.txt"),
                    [$"PASS · editable .slyn, Hello world .sly3mod, native world and Lua export · {game.Region} · {world.Code}",
                    .. built.Entries.Select(entry => entry.FullName)]);
            }

            string Text(string name) => (OverviewPane.FindName(name) as TextBlock)?.Text ?? "";
        }

        async Task CheckWorldStarter(string kind, string code, int oid, int classId, string? tool = null)
        {
            CreateModProject($"{kind} workshop", "SlyForge", kinds.Single(choice => choice.Id == kind));
            if (current != "worlds" || activeWorld?.Code != code || CurrentPlaytestWorld != activeWorld
                || WorldObjectQuery.Text != oid.ToString(System.Globalization.CultureInfo.InvariantCulture) || project?.Category != kind)
                throw new InvalidOperationException($"The {kind} starter did not open its correct original world and object.");
            if (tool is not null && !WorldEditorTools.Children.OfType<Button>().Any(button => (string)button.Tag == tool))
                throw new InvalidOperationException($"The {kind} starter points to a missing native editor tool.");
            await worldIndexTask.WaitAsync(TimeSpan.FromSeconds(15));
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (openWorld is not null && (WorldObjects.SelectedItem is not WorldObjectRow row
                || row.Object.Oid != oid || row.Object.ClassId != classId || (kind == "replace-model" && !WorldMeshFields.IsVisible)))
                throw new InvalidOperationException($"The {kind} starter did not select the actual source record in the world inspector.");
        }

        async Task OpenGroupedDialog()
        {
            var creation = BuildNewProjectDialog();
            creation.Dialog.Show();
            try
            {
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                var panel = (DockPanel)creation.Dialog.Content;
                var layout = (Grid)panel.Children[1];
                var details = (Border)layout.Children[2];
                var create = creation.CreateButton;
                if (!creation.Categories.Items.Cast<TemplateCategory>().Select(category => category.Label)
                        .SequenceEqual(["All templates", "Code and HUD", "Levels and missions", "Models and UV", "Vehicles", "Gadgets", "Blank project"])
                    || creation.Categories.SelectedIndex != 0 || creation.Templates.Items.Count != kinds.Length + 4)
                    throw new InvalidOperationException("The first view must show all project types beside the workflow categories.");
                creation.Categories.SelectedIndex = 1;
                if (!creation.Templates.Items.Cast<ModKind>().Any(kind => kind.Id == "hud-designer") ||
                    !creation.Templates.Items.Cast<ModKind>().Any(kind => kind.Id == "ui-workshop") ||
                    creation.Templates.Items.Cast<ModKind>().Any(kind => kind.Group != ModKindGroup.Starter))
                    throw new InvalidOperationException("The category filter leaked a project type from another category.");
                creation.Search.Text = "no matching template";
                if (creation.Templates.Items.Count != 0 || create.IsEnabled)
                    throw new InvalidOperationException("An empty template search still permits project creation.");
                creation.Categories.SelectedIndex = 0;
                creation.Search.Text = "ship";
                if (creation.Templates.SelectedItem is not ModKind { Id: "ship" } || !create.IsEnabled)
                    throw new InvalidOperationException("The original-controls ship template could not be found and selected by search.");
                creation.Search.Clear();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                var surface = (FrameworkElement)VisualTreeHelper.GetChild(creation.Dialog, 0);
                var dpi = VisualTreeHelper.GetDpi(surface);
                var image = new RenderTargetBitmap((int)Math.Ceiling(surface.ActualWidth * dpi.DpiScaleX),
                    (int)Math.Ceiling(surface.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
                image.Render(surface);
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(image));
                using var capture = File.Create(Path.Combine(output, "new-project-categories.png"));
                encoder.Save(capture);
                if (Grid.GetColumn(details) != 2 || Grid.GetRow(details) != 0)
                    throw new InvalidOperationException("The wide template picker must keep details in the right pane.");
                creation.Dialog.Width = 495;
                creation.Dialog.Height = 380;
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                if (Grid.GetColumn(details) != 1 || Grid.GetRow(details) != 1 || !create.IsVisible || create.ActualHeight <= 0
                    || !creation.Templates.IsVisible || creation.Templates.ActualHeight <= 25)
                    throw new InvalidOperationException("The small project dialog did not stack details while retaining the template list and actions.");
            }
            finally { creation.Dialog.Close(); }
        }

        async Task CreateWithMenu(MenuItem item, string name)
        {
            var accept = Dispatcher.InvokeAsync(() =>
            {
                var dialog = Application.Current.Windows.OfType<Window>().Single(window => window.Title == "New source file");
                var fields = (StackPanel)dialog.Content;
                fields.Children.OfType<TextBox>().Single().Text = name;
                fields.Children.OfType<Button>().Single(button => button.IsDefault).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }, DispatcherPriority.ApplicationIdle);
            item.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            await accept.Task;
        }
    }
}
