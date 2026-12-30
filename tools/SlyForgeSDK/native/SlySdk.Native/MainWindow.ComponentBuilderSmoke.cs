using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Same real windows and checkout as the full build smoke. No compiler or game required.
    private async Task SmokeComponentWizardV2(string output)
    {
        var report = new List<string>();
        await CheckComponentWizard(output, (ok, step) =>
        {
            if (!ok) throw new InvalidOperationException("HUD and camera · " + step);
            report.Add("PASS " + step);
        });
        File.WriteAllLines(Path.Combine(output, "builder-wizard-pass.txt"), report);
    }

    private async Task<(string, ComponentProject, string)> CheckComponentWizard(string output, Action<bool, string> Require)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, "Builder-" + Guid.NewGuid().ToString("N"))).FullName;
        void CheckLayout(ComponentBuilderWindow window, string name)
        {
            window.UpdateLayout();
            bool FitsWidth(FrameworkElement element)
            {
                var start = element.TranslatePoint(new Point(), window);
                return start.X >= -1 && start.X + element.ActualWidth <= window.ActualWidth + 1;
            }
            Require(window.Body.ScrollableWidth < 1 && window.Body.ViewportHeight > 30 &&
                FormElements<TextBlock>(window).Where(t => t.IsVisible).All(FitsWidth) &&
                FormElements<Button>(window).Where(b => b.IsVisible).All(FitsWidth) &&
                new[] { window.Cancel, window.Back, window.Next }.Where(b => b.IsVisible).All(b =>
                {
                    var start = b.TranslatePoint(new Point(), window);
                    return start.Y >= 0 && start.Y + b.ActualHeight <= window.ActualHeight + 1 && b.ActualHeight >= 30;
                }), "labels and footer fit · " + name);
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
            full with { Lens = -1 }, full with { Message = "X\nY" }, full with { Message = "X & Y" },
            full with { Message = new string('x', 49) } })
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
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Require(wizard.Title == "HUD en camera" && wizard.Selection.Parts == ComponentChoice.Speed &&
                wizard.Meters.Items.Count == 1 && wizard.Next.IsDefault && wizard.Cancel.IsCancel &&
                !wizard.Access.IsVisible && !wizard.Back.IsVisible && wizard.Outcome.IsVisible &&
                !string.IsNullOrEmpty(AutomationProperties.GetHelpText(wizard.Speed)), "NL default and keyboard actions");
            CheckLayout(wizard, "NL speedometer");
            CaptureValueForm(wizard, output, "builder-speed-nl.png");
            wizard.Message.Text = full.Message;
            Require(wizard.PresetList.Children.Count == ComponentBuilderWindow.Presets((nl, _) => nl).Length, "all examples available");
            foreach (var button in wizard.PresetList.Children.OfType<Button>())
            {
                button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                var preset = ComponentBuilderWindow.Presets((nl, _) => nl).Single(p => p.Title == (string)button.Content);
                Require(wizard.Selection.Parts == preset.Parts && wizard.Selection.Message == full.Message &&
                    wizard.WelcomePreview.IsVisible == preset.Parts.HasFlag(ComponentChoice.Message) &&
                    wizard.LensPreview.IsVisible == preset.Parts.HasFlag(ComponentChoice.Camera) &&
                    wizard.PresetList.Children.OfType<Button>().Count(b => AutomationProperties.GetItemStatus(b) == "Gekozen") == 1 &&
                    wizard.Next.IsEnabled && wizard.Selection.Problem() == null, "preset · " + preset.Title);
            }
            wizard.SelectPreset(ComponentChoice.Speed);
            wizard.Speed.IsChecked = false;
            Require(!wizard.Next.IsEnabled && wizard.Feedback.IsVisible, "empty selection blocked");
            wizard.Greeting.IsChecked = true;
            wizard.Message.Text = "A & B";
            Require(!wizard.Next.IsEnabled && wizard.Feedback.Text.Contains("Vervang &"), "replace ampersand hint");
            wizard.Message.Text = new string('W', 48);
            Require(wizard.Next.IsEnabled && wizard.SampleMessage.Text == wizard.Message.Text, "48 characters accepted and previewed");
            wizard.Message.Text += "W";
            Require(!wizard.Next.IsEnabled && wizard.Counter.Text == "49 / 48", "overlong text rejected without silent truncation");
            wizard.Message.Text = "café";
            Require(!wizard.Next.IsEnabled, "non-ASCII HUD text blocked");
            wizard.Message.Text = full.Message;
            wizard.Camera.IsChecked = wizard.Altitude.IsChecked = wizard.Distance.IsChecked = wizard.Speed.IsChecked = true;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Require(wizard.Selection == full && wizard.Next.IsEnabled && wizard.Message.IsVisible && wizard.Lens.IsVisible &&
                wizard.Rights.Text.Contains("camera.write") && !wizard.Rights.Text.Contains("ui.input"), "live NL review");
            string running = AutomationProperties.GetName(wizard.Preview);
            wizard.Still.IsChecked = true;
            Require(wizard.SampleLens.Text == "Normale kijkhoek" && running.Contains("+15°") &&
                running.Contains("Snelheid (km/h) 20") && AutomationProperties.GetName(wizard.Preview).Contains("Snelheid (km/h) 0") &&
                wizard.Selection == full, "standing and running affect preview only");
            wizard.Running.IsChecked = true;
            CheckLayout(wizard, "NL all options");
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
            Require(wizard.Location.Text == Path.Combine(root, "Coastal Run", "Coastal Run.slyn") &&
                !wizard.Technical.IsExpanded && wizard.Access.IsVisible && wizard.RightsNote.Text.Contains("kijkhoek"),
                "path, plain language access and collapsed technical details");
            wizard.Back.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(wizard.Selection == full, "back retains components");
            wizard.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(wizard.Next.IsEnabled && wizard.ProjectName.Text == "Coastal Run" &&
                wizard.Files.Text.Contains("src/motion.cpp") && wizard.Files.Text.Contains("include/speed_camera.hpp"),
                "review lists generated sources");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            CheckLayout(wizard, "NL review");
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
            Require(compact.Title == "HUD and camera" && Grid.GetRow(compact.Summary) == 1 &&
                compact.Body.ScrollableHeight > 0 && compact.Body.ScrollableWidth < 1 &&
                compact.Next.IsVisible && compact.Next.ActualHeight >= 30, "compact English layout scrolls vertically");
            CaptureValueForm(compact, output, "builder-compact-en.png");
            compact.Width = compact.MinWidth;
            compact.Height = compact.MinHeight;
            compact.SelectPreset(ComponentProject.All);
            compact.Message.Text = new string('W', 48);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            CheckLayout(compact, "minimum EN choice");
            compact.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(!compact.Browse.IsVisible && compact.Next.IsEnabled && compact.Next.Content.ToString()!.Contains("folder") &&
                !compact.TryCreate(), "choose folder before creating anything");
            compact.ParentFolder = Path.Combine(root, "Missing");
            Require(!compact.Next.IsEnabled && compact.Browse.IsVisible, "unavailable parent blocked");
            compact.ParentFolder = root;
            compact.Technical.IsExpanded = true;
            compact.Body.ScrollToBottom();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Require(compact.Body.ScrollableWidth < 1 && compact.Next.IsVisible && compact.Back.IsVisible, "compact review footer");
            CheckLayout(compact, "minimum EN review with technical details");
            CaptureValueForm(compact, output, "builder-review-compact-en.png");
            compact.Width = 875;
            compact.Height = 694;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Require(Grid.GetRow(compact.Summary) == 0 && Grid.GetColumn(compact.Summary) == 1 &&
                compact.Message.Text.Length == 48, "resize back to wide layout retains input");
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

        // Drive the dialog's real default action, including DialogResult and the parent check.
        var modal = new ComponentBuilderWindow(this, false, () => true, s => s.Replace("F5", "F8"));
        var accept = Dispatcher.InvokeAsync(() =>
        {
            try
            {
                modal.SelectPreset(ComponentChoice.Speed | ComponentChoice.Camera | ComponentChoice.Message);
                modal.Lens.SelectedIndex = 3;
                modal.Message.Text = "Hello from the HUD";
                modal.Body.ScrollToTop();
                CaptureValueForm(modal, output, "builder-choices-en.png");
                modal.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                modal.ProjectName.Text = "City Run";
                modal.Author.Text = "Studio QA";
                modal.ParentFolder = root;
                Require(modal.NextSteps.Text.Contains("F8") && !modal.NextSteps.Text.Contains("F5") &&
                    !Path.Exists(Path.Combine(root, "City Run")) && modal.Next.IsEnabled,
                    "folder selection has no side effects and honours remapped test key");
                CheckLayout(modal, "EN review");
                CaptureValueForm(modal, output, "builder-review-en.png");
                modal.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }
            finally { if (modal.IsVisible) modal.Close(); }
        }, DispatcherPriority.ApplicationIdle);
        bool? accepted = modal.ShowDialog();
        await accept.Task;
        var city = ProjectArchive.Load(modal.CreatedFile ?? throw new InvalidOperationException("No English project was saved."));
        Require(accepted == true && city.ReadText("src/speed.cpp").Contains("Speed (km/h)") &&
            city.ReadText("src/speed_camera.cpp").Contains("ExtraDegrees = 20.f") &&
            city.ReadText("src/message.cpp").Contains("Hello from the HUD") && !city.Entries.ContainsKey("src/distance.cpp"),
            "English primary action creates only selected, customised features");
        return (root, full, complete);
    }

    private async Task SmokeComponentsV1(string output)
    {
        var report = new List<string>();
        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException("HUD and camera · " + step + "\n" + Status.Text);
            report.Add("PASS " + step);
        }
        var (root, full, complete) = await CheckComponentWizard(output, Require);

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
