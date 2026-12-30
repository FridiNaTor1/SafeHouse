using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeGuestDependencies(string output, string package, string? providerSource)
    {
        await SmokeCommandPermissions(output);
        if (package == "--commands") return;
        var root = Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N")));
        var mods = Path.Combine(root, "Mods");
        Directory.CreateDirectory(mods);
        var target = await Task.Run(() => GuestLibrary.Inspect(package));
        var checks = new List<string>();
        Require(target.Regions.SequenceEqual(["Europe"]) && target.Kind == "jetpack", "PAL Jetpack fixture");
        Run("language-nl");
        var file = GuestWorkspace.Create(Path.Combine(root, "Dashboard", "Dashboard.slyn"));
        Open(file);
        project!.Manifest["regions"] = new JsonArray("Europe", "USA");
        var id = project.Manifest["id"]!.ToString();
        OpenText(GuestWorkspace.Manifest);
        var original = CodeEditor.Text;
        Require(DependenciesMenu.IsEnabled && DependenciesButton.IsVisible && !CodeEditor.IsReadOnly
            && BuildToLibraryMenu.Tag as string == "buildToLibrary", "Guest menu and editable manifest");

        var editor = new GuestDependenciesWindow(this, T, original) { Width = 650, Height = 395, FontSize = 15 };
        editor.Show();
        try
        {
            Require(editor.Result == original && !editor.ShowActivated && !ShowActivated, "No activation or implicit edit");
            Require(!editor.HudPanel.IsVisible && !editor.VehicleMenu.IsVisible, "No panel or menu permission for HUD-only projects");
            editor.UpdateLayout();
            Require(editor.RightsTab.IsSelected && editor.Items.Count == 0 && editor.Apply.IsEnabled
                && editor.Feedback.Text.Length == 0 && !editor.BaseRights.IsVisible, "Open on permissions without a draft or warning");
            Require(editor.Scroll.ScrollableHeight < 2 && editor.UiInput.IsVisible && editor.EntityRead.IsVisible
                && !editor.Provider.IsVisible, "Compact permissions fit without scrolling or service controls");
            await Snapshot(editor.Surface, "permissions-compact-nl");
            editor.Codes.IsChecked = true;
            editor.UpdateLayout();
            Require(editor.BaseRights.IsVisible && editor.BaseRights.Text.Contains("hud.write")
                && editor.Result == original, "Showing codes preserves the manifest");
            editor.Codes.IsChecked = false;
            editor.Pages.SelectedItem = editor.ServicesTab;
            editor.UpdateLayout();
            Require(editor.NoCalls.IsVisible && editor.Provider.IsVisible, "Empty services and optional provider");
            editor.Manage.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            editor.UpdateLayout();
            Require(editor.ModsTab.IsSelected && editor.Empty.IsVisible && editor.Apply.IsEnabled
                && !editor.Feedback.IsVisible && !editor.ModScroll.IsVisible, "Required mods empty state without false errors");
            await Snapshot(editor.Surface, "empty-mods-nl");
            editor.Add.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            editor.Add.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            var draft = editor.Items.Single();
            Require(!editor.Apply.IsEnabled && editor.Feedback.Foreground == editor.FindResource("Muted")
                && !draft.Call.IsEnabled && editor.Result == original, "One neutral ID draft. No service grant for a blank row");
            draft.Remove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(editor.Items.Count == 0 && editor.Apply.IsEnabled && editor.Result == original
                && editor.Feedback.Text.Length == 0, "Remove draft without a manifest change");
            editor.Pages.SelectedItem = editor.RightsTab;
            editor.UpdateLayout();
            Require(new[] { editor.CameraRead, editor.CameraWrite }.All(box => box.IsVisible && box.IsChecked == false &&
                box.ActualWidth >= box.DesiredSize.Width - box.Margin.Right - 1), "Camera options fit and default to off");
            editor.CameraWrite.IsChecked = true;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "camera.write"]), "Camera control without reading");
            editor.CameraRead.IsChecked = true;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "camera.read", "camera.write"]), "Camera grant order");
            editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(editor.ExampleCode.Text.Contains(GameApiCatalog.CameraReadExample)
                && editor.ExampleCode.Text.Contains(GameApiCatalog.CameraWriteExample), "Camera examples");
            editor.CameraWrite.IsChecked = false;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "camera.read"]), "Camera read without control");
            editor.CameraRead.IsChecked = false;
            Require(editor.Result == original, "Clear camera permissions restores original");
            editor.EntityRead.IsChecked = true;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "entity.read"]), "No implicit player read");
            editor.PlayerRead.IsChecked = true;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "player.read", "entity.read"]), "Canonical read order");
            editor.EntityRead.IsChecked = false;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "player.read"]), "No implicit entity read");
            editor.PlayerRead.IsChecked = false;
            Require(editor.Result == original, "Clear optional reads restores original");
            editor.Pages.SelectedItem = editor.ModsTab;
            editor.Add.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await editor.ImportPackage(package);
            var row = editor.Items.Single();
            Require(row.Id.Text == target.Id && row.Mode.SelectedIndex == 1 && row.Version.Text == target.Version
                && Directory.GetFileSystemEntries(mods).Length == 0, "Import ID and exact version without installation");
            var imported = editor.Result;
            await editor.ImportPackage(package);
            Require(editor.Items.Count == 1 && editor.Apply.IsEnabled && editor.Result == imported, "Reimport leaves the existing requirement intact");
            row.Mode.SelectedIndex = 0;
            row.Id.Text = id;
            Require(!editor.Apply.IsEnabled, "Self rejected");
            row.Id.Text = target.Id;
            Require(editor.Apply.IsEnabled && !row.Version.IsEnabled, "Any version");
            row.Mode.SelectedIndex = 1;
            row.Version.Text = "01.2.3";
            Require(!editor.Apply.IsEnabled, "Invalid version rejected");
            editor.Pages.SelectedItem = editor.RightsTab;
            editor.UpdateLayout();
            Require(editor.Locate.IsVisible, "Invalid field reachable from other pages");
            editor.Locate.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(editor.ModsTab.IsSelected && row.Version.IsVisible
                && row.Version.BorderBrush == editor.FindResource("Warning"), "Locate returns to the invalid version");
            row.Version.Text = target.Version;
            Require(Dependency(editor.Result).Version == target.Version, "Exact version");
            row.Mode.SelectedIndex = 2;
            var duplicate = editor.AddRow(target.Id, "");
            Require(!editor.Apply.IsEnabled, "Duplicate rejected");
            await Snapshot(editor.Surface, "duplicate-nl");
            duplicate.Remove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(editor.Apply.IsEnabled && Dependency(editor.Result).Version == ">=" + target.Version,
                "Remove and minimum version");
            ApplyGuestDependencies(original, editor.Result);
        }
        finally { editor.Close(); }
        string expected = CodeEditor.Text;
        Run("undo");
        Require(CodeEditor.Text == original && project.ReadText(GuestWorkspace.Manifest) == original, "Single undo");
        Run("redo");
        Require(CodeEditor.Text == expected && project.ReadText(GuestWorkspace.Manifest) == expected, "Redo");
        Run("save");
        Open(file);
        OpenText(GuestWorkspace.Manifest);
        Require(CodeEditor.Text == expected && File.ReadAllText(Path.Combine(Path.GetDirectoryName(file)!, GuestWorkspace.Manifest)) == expected,
            "Saved archive and source");
        Run("language-en");
        editor = new GuestDependenciesWindow(this, T, expected);
        editor.Show();
        try
        {
            Require(editor.Items.Count == 1 && editor.Items[0].Mode.SelectedIndex == 2 && editor.Result == expected, "Reopen");
            await Snapshot(editor.Surface, "permissions-en");
            editor.Codes.IsChecked = true;
            await Snapshot(editor.Surface, "permission-codes-en");
            editor.Pages.SelectedItem = editor.ModsTab;
            var first = editor.Items.Single();
            first.Remove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(!JsonNode.Parse(editor.Result)!.AsObject().ContainsKey("dependencies") && editor.Apply.IsEnabled,
                "Remove last dependency");
            editor.AddRow(target.Id, ">=" + target.Version);
            for (var i = 1; i < 16; ++i) editor.AddRow($"another-mod-{i}", i % 2 == 0 ? "=1.2.3" : "");
            Require(editor.Apply.IsEnabled && !editor.Add.IsEnabled && !editor.Pick.IsEnabled, "Sixteen requirements");
            await Snapshot(editor.Surface, "requirements-en");
        }
        finally { editor.Close(); }

        var world = JsonNode.Parse(expected)!.AsObject();
        world["permissions"]!.AsArray().Add("world.read");
        editor = new GuestDependenciesWindow(this, T, world.ToJsonString());
        editor.Show();
        try
        {
            editor.Pages.SelectedItem = editor.ServicesTab;
            var row = editor.Items.Single();
            row.Call.IsChecked = true;
            editor.Provider.IsChecked = true;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "world.read", "services.provide", "services.call." + target.Id]),
                "Provider and caller after optional read");
            await Snapshot(editor.Surface, "service-en");
            editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(editor.ExampleCode.Text.Contains(GuestDependenciesWindow.CallerCode(target.Id))
                && editor.ExampleCode.Text.Contains(GuestDependenciesWindow.ProviderCode), "Contextual service examples");
            await Snapshot(editor.Surface, "service-examples-en");
            editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            row.Id.Text = "renamed";
            Require(Grants(editor).Last() == "services.call.renamed" && !editor.Result.Contains("services.call." + target.Id), "Call follows rename");
            var other = editor.AddRow("another", "");
            other.Call.IsChecked = true;
            Require(Grants(editor).TakeLast(2).SequenceEqual(["services.call.renamed", "services.call.another"]), "Unique direct calls");
            row.Remove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            other.Remove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "world.read", "services.provide"])
                && editor.Calls.Children.Count == 0, "Provider without dependencies after removal");
            editor.Provider.IsChecked = false;
            Require(Grants(editor).SequenceEqual(["runtime.basic", "hud.write", "world.read"]), "Preserved optional world read");
            editor.WorldRead.IsChecked = false;
            editor.PlayerRead.IsChecked = editor.EntityRead.IsChecked = true;
            ApplyGuestDependencies(expected, editor.Result);
        }
        finally { editor.Close(); }

        OpenText("src/main.cpp");
        var update = EmptyGuestUpdate() ?? throw new InvalidOperationException("Expected a blank update.");
        CodeEditor.Document.Insert(update.Offset, "\n" + GameApiCatalog.PositionExample + "\n");
        var reader = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        Require(reader.ReadsEntities && reader.RequiresLibrary && !reader.HasDependencies && !reader.HasServices && !reader.WorldRead,
            "Player position requires scoped library staging without dependencies");
        try
        {
            GuestBuild.Stage(reader, Path.Combine(root, "Raw"));
            throw new InvalidOperationException("Raw entity staging accepted");
        }
        catch (InvalidDataException) { }
        var staged = Path.Combine(root, "StagedReader");
        await Task.Run(() => GuestLibrary.StageTest(mods, reader, "Europe", staged));
        var scoped = await Task.Run(() => GuestLibrary.List(staged).Single());
        Require(scoped.Enabled && scoped.Permissions.SequenceEqual(["runtime.basic", "hud.write", "player.read", "entity.read"])
            && Directory.GetFileSystemEntries(mods).Length == 0, "Isolated exact player position grant");
        CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, update.Source);
        OpenText(GuestWorkspace.Manifest);
        ApplyGuestDependencies(CodeEditor.Text, expected);
        var build = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        var info = await Task.Run(() => GuestLibrary.InspectBuild(build));
        Require(build.HasDependencies && info.Dependencies.Single().Id == target.Id, "Compiled v3 dependency");
        var library = new GuestLibraryWindow(this, T, "Europe", build: build);
        library.Show();
        try
        {
            await library.LoadFolder(mods);
            Require(library.Install.IsEnabled && library.Requirements.Text.Contains(target.Id)
                && library.Blockers.Text.Contains("Install ") && !library.Launch.IsEnabled, "Review missing package");
            await library.Apply(library.Install);
            Require(!library.Grant.IsEnabled && !library.Launch.IsEnabled, "Missing package blocks approval");
            await library.Review(package);
            await library.Apply(library.Install);
            Select(library, id);
            Require(!library.Grant.IsEnabled && library.Blockers.Text.Contains("Approve ") && !library.Launch.IsEnabled, "No implicit approval");
            Select(library, target.Id);
            await library.Apply(library.Grant);
            Select(library, id);
            Require(library.Grant.IsEnabled && library.Blockers.Text.Contains("USA") && !library.Blockers.Text.Contains("PAL"), "Partial region support");
            await library.Apply(library.Grant);
            Require(library.Launch.IsEnabled && library.State.Text.Contains("PAL"), "Enabled in PAL");
            library.Region.SelectedIndex = 1;
            Require(!library.Launch.IsEnabled, "USA launch blocked");
            await Snapshot(library.Surface, "region-en");
            Select(library, target.Id);
            await library.Apply(library.Disable);
        }
        finally { library.Close(); }
        Run("language-nl");
        library = new GuestLibraryWindow(this, T, "Europe") { Width = 680, Height = 460, FontSize = 15 };
        library.Show();
        try
        {
            await library.LoadFolder(mods);
            Select(library, id);
            Require(!library.Launch.IsEnabled && library.Disable.IsVisible && library.State.Text.Contains("geblokkeerd")
                && library.Blockers.Text.Contains("PAL") && library.Blockers.Text.Contains("USA"), "Retained blocked approval");
            await Snapshot(library.Surface, "blocked-nl");
            await library.Apply(library.Disable);
            Require((await Task.Run(() => GuestLibrary.List(mods))).All(item => !item.Enabled), "Revoked both approvals");
        }
        finally { library.Close(); }
        if (providerSource?.EndsWith(".sly3mod", StringComparison.OrdinalIgnoreCase) == true)
        {
            var providerFile = GuestWorkspace.Create(Path.Combine(root, "Provider", "Provider.slyn"), "jetpack", providerSource);
            Open(providerFile);
            OpenText(GuestWorkspace.Manifest);
            var prior = CodeEditor.Text;
            editor = new GuestDependenciesWindow(this, T, prior) { Width = 650, Height = 395, FontSize = 15 };
            editor.Show();
            try
            {
                Require(!editor.VehicleMenu.IsVisible, "No vehicle menu for ability projects");
                Require(editor.HudPanel.IsVisible && editor.HudPanel.IsChecked == true && editor.Result == prior, "Panel requested by sample");
                editor.HudPanel.IsChecked = false;
                Require(Grants(editor).SequenceEqual(["runtime.basic", "behavior.ability"]), "Remove optional panel grant");
                editor.HudPanel.IsChecked = true;
                editor.Provider.IsChecked = true;
                editor.CameraWrite.IsChecked = true;
                Require(Grants(editor).SequenceEqual(["runtime.basic", "behavior.ability", "hud.panel", "camera.write", "services.provide"]),
                    "Camera control after optional panel and before services");
                editor.CameraWrite.IsChecked = false;
                Require(Grants(editor).SequenceEqual(["runtime.basic", "behavior.ability", "hud.panel", "services.provide"]),
                    "Preserve panel before service grants");
                await Snapshot(editor.Surface, "panel-compact-nl");
                editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Require(editor.ExampleCode.Text.Contains(GameApiCatalog.PanelExample), "Panel example");
                ApplyGuestDependencies(prior, editor.Result);
            }
            finally { editor.Close(); }
            OpenText("src/main.cpp");
            CodeEditor.AppendText("\n" + GuestDependenciesWindow.ProviderCode + "\n");
            var provider = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
            Require(provider.UsesPanel && provider.HasServices && !provider.HasDependencies, "Compiled provider without dependencies");
            Open(file);
            OpenText(GuestWorkspace.Manifest);
            prior = CodeEditor.Text;
            editor = new GuestDependenciesWindow(this, T, prior) { Width = 650, Height = 395, FontSize = 15 };
            editor.Show();
            try
            {
                editor.Pages.SelectedItem = editor.ServicesTab;
                editor.Items.Single().Call.IsChecked = true;
                await Snapshot(editor.Surface, "caller-compact-nl");
                ApplyGuestDependencies(prior, editor.Result);
            }
            finally { editor.Close(); }
            OpenText("src/main.cpp");
            var stub = CodeEditor.Text.IndexOf("sly_mod_update(float seconds) {}", StringComparison.Ordinal);
            if (stub < 0) throw new InvalidOperationException("Unexpected starter source.");
            CodeEditor.Document.Insert(CodeEditor.Text.IndexOf('{', stub) + 1,
                "\n" + GuestDependenciesWindow.CallerCode(target.Id) + "\n");
            var caller = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
            Require(caller.HasServices && caller.HasDependencies, "Compiled caller");
            Open(file);
            OpenText(GuestWorkspace.Manifest);
            editor = new GuestDependenciesWindow(this, T, CodeEditor.Text);
            Require(editor.Items.Single().Call.IsChecked == true && editor.Result == CodeEditor.Text, "Call saved and reopened");
            library = new GuestLibraryWindow(this, T, "Europe", build: caller);
            library.Show();
            try
            {
                await library.LoadFolder(mods);
                Require(library.Blockers.Text.Contains("geen C++-service") && library.Rights.Text.Contains("services.call." + target.Id),
                    "Missing provider and exact call permission shown");
                await library.Apply(library.Install);
                await library.Review(provider.Package);
                Require(library.Rights.Text.Contains("services.provide") && library.Rights.Text.Contains("hud.panel"),
                    "Provider and panel permissions shown");
                await library.Apply(library.Install);
                Require((await Task.Run(() => GuestLibrary.List(mods))).All(item => !item.Enabled), "Both service grants initially off");
                await library.Apply(library.Grant);
                Select(library, id);
                Require(library.Grant.IsEnabled && library.Grant.IsVisible && library.Rights.Text.Contains("services.call." + target.Id),
                    "Caller still needs separate approval");
                Require(library.Feedback.Text.Length == 0, "Previous approval feedback cleared on selection");
                await Snapshot(library.Surface, "service-grants-nl");
                await library.Apply(library.Grant);
                var granted = await Task.Run(() => GuestLibrary.List(mods));
                Require(granted.Length == 2 && granted.All(item => item.ActiveRegions.SequenceEqual(["Europe"])), "Both approved for PAL");
                await library.Apply(library.Disable);
                Select(library, target.Id);
                await library.Apply(library.Disable);
                Require(!library.Launch.IsEnabled, "Both service grants revoked");
            }
            finally { library.Close(); }
        }
        File.WriteAllLines(Path.Combine(output, "dependencies-pass.txt"), checks);

        static string[] Grants(GuestDependenciesWindow view) => GuestLibrary.ReadPermissions(JsonNode.Parse(view.Result)!.AsObject());

        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException(step);
            checks.Add("PASS " + step);
        }

        static GuestLibrary.Dependency Dependency(string text) => GuestLibrary.ReadDependencies(JsonNode.Parse(text)!.AsObject()).Single();

        static void Select(GuestLibraryWindow view, string id)
        {
            for (int i = 0; i < view.Installed.Items.Count; i++)
            {
                view.Installed.SelectedIndex = i;
                if (view.Identity.Text.StartsWith(id + " ", StringComparison.Ordinal)) return;
            }
            throw new InvalidOperationException($"Missing {id}. " + view.Feedback.Text);
        }

        Task Snapshot(Border surface, string name) => CapturePermissions(surface, output, name);
    }

    private async Task SmokeCommandPermissions(string output)
    {
        const string id = "test-commands";
        var checks = new List<string>();
        var covered = new HashSet<string>(StringComparer.Ordinal);
        foreach (var (kind, extended, english) in new (string?, bool, bool)[]
                 { (null, false, false), (null, false, true), ("jetpack", true, false), ("coupe", true, true),
                   ("jetpack", false, true), ("coupe", false, false) })
        {
            string role = GuestBehavior.Role(kind, extended) is { } behavior ? "behavior." + behavior : "hud.write";
            var manifest = new JsonObject
            {
                ["id"] = id, ["version"] = "1.0.0", ["runtime"] = GuestBehavior.Runtime(kind, id, extended),
                ["permissions"] = new JsonArray("runtime.basic", role),
                ["dependencies"] = new JsonArray(new JsonObject { ["id"] = "weather" })
            };
            var original = manifest.ToJsonString();
            var language = english ? "en" : "nl";
            var scenario = $"{role}-{language}";
            var editor = new GuestDependenciesWindow(this, (nl, en) => english ? en : nl, original)
                { Width = english ? 866 : 650, Height = english ? 525 : 395, FontSize = english ? 13 : 15 };
            editor.Show();
            try
            {
                editor.UpdateLayout();
                Require(editor.RightsTab.IsSelected && editor.Apply.IsEnabled && editor.Result == original,
                    "No edits on open");
                if (kind == null && !english)
                    Require(editor.Scroll.ScrollableHeight < 2, "Compact basic rights still fit");
                editor.Pages.SelectedItem = editor.CommandsTab;
                editor.UpdateLayout();
                var options = editor.CommandOptions;
                covered.UnionWith(options.Keys);
                Require(options.ContainsKey("equipment.write") == (role == "behavior.ability")
                    && options.ContainsKey("vehicle.write") == (role == "behavior.vehicle")
                    && options.ContainsKey("vehicle.read") == (role == "behavior.vehicle")
                    && new[] { "entity.write", "physics.write", "player.write" }.All(key => options.ContainsKey(key) == (kind == null)),
                    "Only valid operations are available for this role");
                Require(editor.CommandScroll.ViewportHeight > 60 && editor.CommandScroll.ScrollableWidth == 0
                    && options.Values.All(box => box.IsVisible && box.ActualWidth >= 200 && box.IsChecked == false),
                    "Commands fit the viewport horizontally and start unchecked");
                foreach (var (key, box) in options)
                {
                    box.IsChecked = true;
                    if (!editor.Apply.IsEnabled || !Grants().Contains(key))
                        throw new InvalidOperationException($"{scenario} cannot request {key}. {editor.Feedback.Text}");
                    box.IsChecked = false;
                    if (!editor.Apply.IsEnabled || editor.Result != original)
                        throw new InvalidOperationException($"{scenario} leaked a permission after clearing {key}.");
                }
                Require(editor.Result == original, "Each supported right can be added and undone independently");
                if (kind == null)
                {
                    options["physics.write"].IsChecked = options["player.write"].IsChecked = true;
                    options["physics.write"].IsChecked = false;
                    Require(Grants().SequenceEqual(["runtime.basic", role, "player.read", "entity.read", "player.write"]),
                        "Overlapping actor writes keep the required reads");
                    editor.EntityRead.IsChecked = false;
                    Require(editor.Result == original, "Removing a prerequisite clears dependent writes and implicit reads");
                    editor.PlayerRead.IsChecked = true;
                    options["entity.write"].IsChecked = true;
                    options["entity.write"].IsChecked = false;
                    Require(Grants().SequenceEqual(["runtime.basic", role, "player.read"]), "Manual reads survive an edit");
                    editor.PlayerRead.IsChecked = false;
                    editor.UiInput.IsChecked = true;
                }
                else if (extended) editor.HudPanel.IsChecked = true;
                if (role == "behavior.ability") options["equipment.write"].IsChecked = true;
                if (role == "behavior.vehicle") options["vehicle.write"].IsChecked = true;
                options["events.subscribe"].IsChecked = true;
                editor.Provider.IsChecked = editor.Items.Single().Call.IsChecked = true;
                options["assets.write"].IsChecked = true;
                Require(Grants().TakeLast(4).SequenceEqual(["assets.read", "assets.write", "services.provide", "services.call.weather"]),
                    "Asset reads precede writes and services follow commands");
                options["assets.read"].IsChecked = false;
                Require(!Grants().Contains("assets.write") && editor.Apply.IsEnabled, "Revoking asset access also revokes loading");
                var current = editor.Result;
                var reopened = new GuestDependenciesWindow(this, T, current);
                try
                {
                    Require(reopened.Result == current && reopened.CommandOptions["events.subscribe"].IsChecked == true,
                        "Reopening preserves the manifest verbatim");
                    reopened.CameraRead.IsChecked = true;
                    var edited = GuestLibrary.ReadPermissions(JsonNode.Parse(reopened.Result)!.AsObject());
                    Require(edited.Contains("camera.read") && edited.Where(key => key != "camera.read").SequenceEqual(Grants()),
                        "Editing a basic permission preserves commands, menu choices and dependencies");
                }
                finally { reopened.Close(); }
                if (kind == null || extended)
                    await CapturePermissions(editor.Surface, output, $"commands-{scenario}");
                editor.CommandSearch.Text = "MATERIAL read";
                editor.UpdateLayout();
                Require(options.Values.Count(box => box.IsVisible) == 1 && options["render.material.read"].IsVisible,
                    "Code search accepts multiple words and ignores case");
                editor.SelectedOnly.IsChecked = true;
                editor.UpdateLayout();
                Require(editor.NoCommands.IsVisible && editor.Result == current, "Empty results preserve all grants");
                editor.ClearCommands.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                editor.SelectedOnly.IsChecked = true;
                editor.UpdateLayout();
                Require(options.Values.All(box => box.IsVisible == (box.IsChecked == true))
                    && editor.Result == current, "Filtering never changes the manifest");
                editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Require(editor.ExampleCode.Text.Contains("SLY_EVENT(") && editor.ExampleCode.Text.Contains(GuestDependenciesWindow.ProviderCode)
                    && editor.ExampleCode.Text.Contains(GuestDependenciesWindow.CallerCode("weather")),
                    "C++ examples include the command callback and the existing service call");
            }
            finally { editor.Close(); }

            string[] Grants() => GuestLibrary.ReadPermissions(JsonNode.Parse(editor.Result)!.AsObject());
            void Require(bool ok, string step)
            {
                if (!ok) throw new InvalidOperationException($"{scenario} · {step}. {editor.Feedback.Text}");
                checks.Add($"PASS {scenario} · {step}");
            }
        }
        if (!covered.SetEquals(GuestLibrary.CommandPermissions))
            throw new InvalidOperationException("Command editor coverage differs from the SDK.");
        checks.Add($"PASS {covered.Count} distinct command permissions");
        File.WriteAllLines(Path.Combine(output, "command-permissions-pass.txt"), checks);
    }

    private static async Task CapturePermissions(Border surface, string output, string name)
    {
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        surface.UpdateLayout();
        var dpi = VisualTreeHelper.GetDpi(surface);
        var image = new RenderTargetBitmap((int)(surface.ActualWidth * dpi.DpiScaleX), (int)(surface.ActualHeight * dpi.DpiScaleY),
            dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
        image.Render(surface);
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(image));
        using var stream = File.Create(Path.Combine(output, name + ".png"));
        png.Save(stream);
    }
}
