using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeVehicleHud(string output)
    {
        Directory.CreateDirectory(output);
        var original = Environment.GetEnvironmentVariable("SLYFORGE_VEHICLE_HUD_SAMPLE")
            ?? new BundledSample("canal-coupe", "Canal Coupe", "PAL").Source;
        string digest = ProjectArchive.FileHash(original);
        var file = GuestWorkspace.CreateRecovered(ProjectArchive.Load(original),
            Path.GetFullPath(Path.Combine(output, "Vehicle HUD", "Canal Coupe.slyn")));
        Run("language-nl");
        Open(file);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        const string main = GuestWorkspace.CppMain;
        Check(HasVehicleHud && !HasHudDesign && sourcePath == main && HudDesignerMenu.IsEnabled
            && HudDesignerButton.IsVisible && !CodeEditor.IsReadOnly, "Vehicle UI entry point");
        var before = project!.ReadText(GuestWorkspace.Manifest);
        const string comment = "\n// Garage · panel.rect(444, 385, 144, 45, 0x121320ed);\n";
        CodeEditor.AppendText(comment);
        string source = CodeEditor.Text;
        var hud = new VehicleHud(source);
        Check(hud.HasPanel && hud.HasMenu && hud.HasGarage && hud.Generate() == source, "Lossless parse");
        var custom = new VehicleHud(source.Replace("percent > 25", "percent > customLimit()"));
        Check(!custom.HasPanel && custom.HasMenu && custom.HasGarage, "Unknown expression locked");
        custom.Values["name"] = "Special";
        Check(custom.Generate().Contains("percent > customLimit()") && custom.Generate().EndsWith(comment),
            "Custom panel unchanged");
        Check(!new VehicleHud("/*\n" + source + "\n*/").HasPanel, "Commented code ignored");
        Check(!new VehicleHud("#if 0\n" + source + "\n#endif\n").HasPanel, "Inactive code ignored");
        var exercise = Dispatcher.InvokeAsync(async () =>
        {
            var window = OwnedWindows.OfType<VehicleHudWindow>().Single();
            try
            {
                Check(window.Inputs["speedSize"].Text == "15" && window.Stage.Children.Count == 5,
                    "Panel opened from project");
                window.Nudge(-800, -800);
                Check(window.Inputs["panelX"].Text == "12" && window.Inputs["panelY"].Text == "12"
                    && window.Inputs["barX"].Text == "21" && window.Inputs["speedY"].Text == "14",
                    "Move every HUD layer together and preserve the safe area");
                Click(window.Undo);
                Check(!window.Save.IsEnabled && window.Inputs["barX"].Text == "453", "Undo move in one step");
                window.Inputs["panelX"].Text = "620";
                Check(!window.Save.IsEnabled, "Out-of-bounds blocked");
                Click(window.Undo);
                Check(window.Inputs["panelX"].Text == "444", "Undo geometry");
                window.Nudge(-14, 0);
                window.Inputs["panelW"].Text = "150";
                window.Inputs["speedSize"].Text = "16";
                window.Inputs["speedColor"].Text = "9080ff00";
                Check(!window.Save.IsEnabled, "Invisible colour blocked");
                window.Inputs["speedColor"].Text = "b9defaff";
                window.Inputs["hpSuffix"].Text = " LIFE";
                window.Inputs["damaged"].Text = "fc796fff";
                Click(window.Undo);
                Click(window.Redo);
                window.Health.Value = 18;
                Check(window.Save.IsEnabled && window.Stage.Children.OfType<TextBlock>().Any(x => x.Text == "18/100 LIFE"),
                    "Preview with low HP");
                await CapturePermissions(window.Surface, output, "vehicle-panel-nl");
                window.Inspector.ScrollToBottom();
                await CapturePermissions(window.Surface, output, "vehicle-panel-bars-nl");
                window.Sections.SelectedIndex = 1;
                window.Inputs["name"].Text = "Coupé \"Blue\"";
                window.Inputs["category"].Text = "Auto's";
                window.Inputs["nlTitle"].Text = new string('é', 24);
                Check(!window.Save.IsEnabled, "UTF-8 byte limit");
                window.Inputs["nlTitle"].Text = "Mijn garage";
                window.Inputs["nlEnter"].Text = "Instappen maar";
                window.Locale.SelectedIndex = 1;
                window.Inputs["enEnter"].Text = "Hop in";
                window.Width = window.MinWidth;
                window.Height = window.MinHeight;
                await CapturePermissions(window.Surface, output, "vehicle-garage-compact");
                Check(window.Inputs["enEnter"].IsVisible && window.Save.IsEnabled && Fits(window.Save, window.Surface)
                    && Fits(window.GarageTab, window.Surface) && window.Inspector.ActualHeight > 160,
                    "Compact garage dimensions");
                window.Inspector.ScrollToBottom();
                window.MenuPreview.ScrollToBottom();
                await CapturePermissions(window.Surface, output, "vehicle-prompts-compact");
                Check(Fits(window.Inputs["enNotice"], window.Surface), "Last translation reachable");
                Click(window.Save);
            }
            finally
            {
                if (window.IsVisible)
                {
                    while (window.Undo.IsEnabled) Click(window.Undo);
                    window.Close();
                }
            }
        }, DispatcherPriority.ApplicationIdle);
        Click(HudDesignerButton);
        await exercise.Task.Unwrap();
        var expected = new VehicleHud(source);
        foreach (var (key, value) in new Dictionary<string, string>
        {
            ["panelX"] = "430", ["panelW"] = "150", ["speedX"] = "439", ["hpX"] = "439", ["barX"] = "439", ["trackX"] = "439",
            ["speedSize"] = "16", ["speedColor"] = "b9defaff", ["hpSuffix"] = " LIFE",
            ["damaged"] = "fc796fff", ["name"] = "Coupé \"Blue\"", ["category"] = "Auto's", ["nlTitle"] = "Mijn garage",
            ["nlEnter"] = "Instappen maar", ["enEnter"] = "Hop in"
        }) expected.Values[key] = value;
        string edited = expected.Generate();
        string loose = Path.Combine(Path.GetDirectoryName(file)!, main);
        Check(edited == CodeEditor.Text && edited.EndsWith(comment) && !modified && File.ReadAllText(loose) == edited
            && ProjectArchive.Load(file).ReadText(main) == edited && project!.ReadText(GuestWorkspace.Manifest) == before,
            "Source, snapshot, editor and manifest");
        Run("language-en");
        Open(file);
        var verify = Dispatcher.InvokeAsync(async () =>
        {
            var window = OwnedWindows.OfType<VehicleHudWindow>().Single();
            try
            {
                window.Width = window.MinWidth;
                window.Height = window.MinHeight;
                await CapturePermissions(window.Surface, output, "vehicle-panel-en-compact");
                Check(window.Inputs["speedColor"].Text == "b9defaff" && Fits(window.Save, window.Surface)
                    && window.Stage.ActualWidth == 640 && window.Stage.ActualHeight == 448, "Reopen geometry");
                window.Sections.SelectedIndex = 1;
                Check(window.Inputs["name"].Text == "Coupé \"Blue\"" && window.Inputs["enEnter"].Text == "Hop in",
                    "Reopen translated menu");
                window.Locale.SelectedIndex = 0;
                Check(window.Inputs["nlEnter"].Text == "Instappen maar" && !window.Save.IsEnabled, "Locale preservation");
                Click(window.Code);
            }
            finally { if (window.IsVisible) window.Close(); }
        }, DispatcherPriority.ApplicationIdle);
        Run("hud-designer");
        await verify.Task.Unwrap();
        Check(sourcePath == main && CodeEditor.Text == edited && !modified, "Back to C++");
        var build = await BuildActiveGuest() ?? throw new InvalidOperationException("Vehicle HUD build failed. " + Status.Text);
        var info = GuestLibrary.InspectBuild(build);
        Check(info.Id == "canal-coupe" && ProjectArchive.FileHash(original) == digest
            && File.ReadAllText(loose) == edited && project!.ReadText(GuestWorkspace.Manifest) == before,
            "Vehicle identity, source and original sample");
        File.WriteAllText(Path.Combine(output, "vehicle-hud-pass.json"), JsonSerializer.Serialize(new
        {
            file, original, digest, fields = hud.Values.Count, build.Package, build.Sha256, info.Permissions
        }, new JsonSerializerOptions { WriteIndented = true }));

        static void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        static bool Fits(FrameworkElement element, Border surface)
        {
            Point end = element.TranslatePoint(new Point(element.ActualWidth, element.ActualHeight), surface);
            return element.IsVisible && element.ActualWidth > 0 && end.X <= surface.ActualWidth + 1 && end.Y <= surface.ActualHeight + 1;
        }
        static void Check(bool success, string step)
        {
            if (!success) throw new InvalidOperationException("Vehicle HUD failed. " + step);
        }
    }
}
