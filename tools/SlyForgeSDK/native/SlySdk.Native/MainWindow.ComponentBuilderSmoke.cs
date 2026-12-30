using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeComponentsV1(string output)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, "Builder-" + Guid.NewGuid().ToString("N"))).FullName;
        var report = new List<string>();
        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException("Project Builder · " + step + "\n" + Status.Text);
            report.Add("PASS " + step);
        }

        // Every nonempty subset must compose once, with a single entry point and no unused rights.
        var full = new ComponentProject(ComponentProject.All, "Ready \"A\" \\ B", 15, true);
        for (int mask = 1; mask <= (int)ComponentProject.All; mask++)
        {
            var choice = full with { Parts = (ComponentChoice)mask };
            var files = choice.Sources();
            var main = files[GuestWorkspace.CppMain];
            var grants = choice.Permissions();
            bool camera = choice.Has(ComponentChoice.Camera), panel = choice.Has(ComponentProject.Meters);
            Require(files.Keys.All(GuestWorkspace.Source) &&
                files.Keys.Where(k => k.EndsWith(".hpp")).All(k => files.ContainsKey("src/" + Path.GetFileNameWithoutExtension(k) + ".cpp")) &&
                main.Split("void sly_mod_update(").Length == 2 &&
                main.Split("read_motion(seconds)").Length == (panel || camera ? 2 : 1) &&
                files.ContainsKey("src/message.cpp") == choice.Has(ComponentChoice.Message) &&
                files.ContainsKey("src/dashboard.cpp") == panel && files.ContainsKey("src/speed_camera.cpp") == camera &&
                grants.Distinct().Count() == grants.Length && grants.Contains("ui.draw") == panel &&
                grants.Contains("camera.write") == camera && grants.Contains("player.read") == (panel || camera),
                "compose " + choice.Parts);
        }

        foreach (var invalid in new[] { full with { Parts = 0 }, full with { Parts = (ComponentChoice)64 },
            full with { Lens = -1 }, full with { Message = "X\nY" }, full with { Message = new string('x', 49) } })
        {
            try { invalid.Create(root, "Rejected", "Smoke"); throw new InvalidOperationException("Invalid input accepted."); }
            catch (InvalidDataException) { }
        }
        Require(!Directory.EnumerateFileSystemEntries(root).Any(), "invalid inputs leave no files");

        bool allow = false;
        var wizard = new ComponentBuilderWindow(this, true, () => allow) { ShowActivated = false, ParentFolder = root };
        string complete;
        wizard.Show();
        try
        {
            wizard.Message.Text = full.Message;
            foreach (var button in wizard.PresetList.Children.OfType<Button>())
            {
                button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                var preset = ComponentBuilderWindow.Presets((nl, _) => nl).Single(p => p.Title == (string)button.Content);
                Require(wizard.Selection.Parts == preset.Parts && wizard.Selection.Message == full.Message &&
                    wizard.Next.IsEnabled && wizard.Selection.Problem() == null, "preset · " + preset.Title);
            }
            wizard.SelectPreset(ComponentChoice.Speed);
            wizard.Speed.IsChecked = false;
            Require(!wizard.Next.IsEnabled && wizard.Feedback.IsVisible, "empty selection blocked");
            wizard.Greeting.IsChecked = true;
            wizard.Message.Text = "café";
            Require(!wizard.Next.IsEnabled, "non-ASCII HUD text blocked");
            wizard.Message.Text = full.Message;
            wizard.Camera.IsChecked = wizard.Altitude.IsChecked = wizard.Distance.IsChecked = wizard.Speed.IsChecked = true;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Require(wizard.Selection == full && wizard.Next.IsEnabled && wizard.Message.IsVisible && wizard.Lens.IsVisible &&
                wizard.Rights.Text.Contains("camera.write") && !wizard.Rights.Text.Contains("ui.input"), "live NL review");
            CaptureValueForm(wizard, output, "builder-choices-nl.png");
            wizard.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            wizard.ProjectName.Text = "CON";
            Require(!wizard.Next.IsEnabled, "reserved Windows device");
            wizard.ProjectName.Text = "../escape";
            Require(!wizard.Next.IsEnabled, "folder traversal blocked");
            wizard.ProjectName.Text = "Coastal Run";
            wizard.Author.Text = " ";
            Require(!wizard.Next.IsEnabled, "blank author");
            wizard.Author.Text = "Smoke";
            wizard.Back.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(wizard.Selection == full, "back retains components");
            wizard.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(wizard.Next.IsEnabled && wizard.ProjectName.Text == "Coastal Run" &&
                wizard.Files.Text.Contains("src/motion.cpp") && wizard.Files.Text.Contains("include/speed_camera.hpp"),
                "review lists generated sources");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            CaptureValueForm(wizard, output, "builder-review-nl.png");
            Require(!wizard.TryCreate() && !Directory.EnumerateFileSystemEntries(root).Any(), "cancelled project switch writes nothing");
            allow = true;
            Require(wizard.TryCreate(), "create through wizard · " + wizard.Feedback.Text);
            complete = wizard.CreatedFile!;
            Require(!wizard.TryCreate() && !wizard.Next.IsEnabled, "existing project rejected in dialog");
        }
        finally { wizard.Close(); }

        var compact = new ComponentBuilderWindow(this, false, () => false)
            { ShowActivated = false, Width = 430, Height = 395, FontSize = 16 };
        compact.Show();
        try
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Require(compact.Title == "Project Builder" && Grid.GetRow(compact.Summary) == 1 &&
                compact.Body.ScrollableHeight > 0 && compact.Body.ScrollableWidth < 1 &&
                compact.Next.IsVisible && compact.Next.ActualHeight >= 30, "compact English layout scrolls vertically");
            CaptureValueForm(compact, output, "builder-compact-en.png");
            compact.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            compact.Body.ScrollToBottom();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Require(compact.Body.ScrollableWidth < 1 && compact.Next.IsVisible && compact.Back.IsVisible, "compact review footer");
            CaptureValueForm(compact, output, "builder-review-compact-en.png");
        }
        finally { compact.Close(); }

        var archive = ProjectArchive.Load(complete);
        var workspace = GuestWorkspace.Load(archive, complete);
        Require(full.Sources().All(pair => archive.ReadText(pair.Key) == pair.Value &&
            File.ReadAllText(workspace.Safe(pair.Key)) == pair.Value), "portable and editable C++ files match");
        var before = ProjectArchive.FileHash(complete);
        try { full.Create(root, "Coastal Run", "Smoke"); throw new InvalidOperationException("Existing project overwritten."); }
        catch (IOException) { }
        workspace.CheckDisk();
        Require(ProjectArchive.FileHash(complete) == before, "duplicate leaves original archive and checkout untouched");

        foreach (var (name, parts, expected) in new (string, ComponentChoice, string[])[] {
            ("Message", ComponentChoice.Message, ["runtime.basic", "hud.write"]),
            ("Lens", ComponentChoice.Camera, ["runtime.basic", "hud.write", "player.read", "entity.read", "camera.read", "camera.write"]),
            ("Meters", ComponentProject.Meters, ["runtime.basic", "hud.write", "player.read", "entity.read", "ui.draw"]),
            ("Coastal Run", ComponentProject.All, ["runtime.basic", "hud.write", "player.read", "entity.read", "camera.read", "camera.write", "ui.draw"])
        })
        {
            string file = parts == ComponentProject.All ? complete :
                (full with { Parts = parts, Dutch = false }).Create(root, name, "Smoke");
            Open(file);
            Require(IsGuestProject && sourcePath == GuestWorkspace.CppMain && !CodeEditor.IsReadOnly,
                "editable C++ entry point · " + name);
            if (parts == ComponentProject.All)
            {
                OpenText("src/speed_camera.cpp");
                CodeEditor.Text = CodeEditor.Text.Replace("ExtraDegrees = 15.f", "ExtraDegrees = 12.f");
                var expectedText = CodeEditor.Text;
                WriteProject(file, false);
                Open(file);
                OpenText("src/speed_camera.cpp");
                Require(expectedText.Contains("ExtraDegrees = 12.f") && CodeEditor.Text == expectedText &&
                    ProjectArchive.Load(file).ReadText("src/speed_camera.cpp") == expectedText &&
                    File.ReadAllText(guestWorkspace!.Safe("src/speed_camera.cpp")) == expectedText, "custom edit survives save and reopen");
                var currentProject = project;
                var cancel = Dispatcher.InvokeAsync(() =>
                {
                    var dialog = OwnedWindows.OfType<ComponentBuilderWindow>().Single(w => w.IsVisible);
                    dialog.Close();
                }, DispatcherPriority.ApplicationIdle);
                OpenComponentBuilder();
                await cancel.Task;
                Require(project == currentProject && CodeEditor.Text == expectedText, "cancel from open project retains editor");
            }

            var build = await BuildActiveGuest() ?? throw new InvalidOperationException(name + " failed to build. " + Status.Text);
            var info = await Task.Run(() => GuestLibrary.InspectBuild(build));
            bool Imports(string symbol) => build.Inspection.Imports.Any(item => item.Module == "sly" && item.Name == symbol);
            Require(info.Permissions.SequenceEqual(expected) && info.Regions.Order().SequenceEqual(["Europe", "USA"]) &&
                !info.Enabled && info.Abi == "0.1" && GuestPermissionHints.Detect(info, build.Inspection) == null &&
                Imports("sly_hud_set_message") == parts.HasFlag(ComponentChoice.Message) &&
                Imports("sly_player_get_entity") == expected.Contains("player.read") &&
                Imports("sly_entity_get_position") == expected.Contains("entity.read") &&
                Imports("sly_camera_get_state") == expected.Contains("camera.read") &&
                Imports("sly_camera_set_fov") == expected.Contains("camera.write") &&
                Imports("sly_ui_submit") == expected.Contains("ui.draw") && !Imports("sly_ui_input"),
                $"package {name} · {build.Sha256} · {string.Join(", ", expected)}");
        }
        await Capture(Path.Combine(output, "builder-editor.png"));
        File.WriteAllLines(Path.Combine(output, "builder-pass.txt"), report);
    }
}
