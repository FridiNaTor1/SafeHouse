using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeUiWorkshop(string output)
    {
        Run("language-en");
        var file = GuestWorkspace.Create(Path.GetFullPath(Path.Combine(output, "Pulse", "Pulse Workshop.slyn")), uiWorkshop: true);
        Open(file);
        Require(IsGuestProject && sourcePath == "src/main.cpp" && !CodeEditor.IsReadOnly
            && CodeEditor.Text.Contains("ui::LeftStick") && CodeEditor.Text.Contains("ui::submit("), "Editable source");
        var original = project!.ReadText(GuestWorkspace.Manifest);
        var editor = new GuestDependenciesWindow(this, T, original) { Width = 650, Height = 395, FontSize = 15 };
        editor.Show();
        try
        {
            await CapturePermissions(editor.Surface, output, "ui-permissions");
            Require(editor.UiDraw.IsVisible && editor.UiInput.IsVisible && editor.UiDraw.IsChecked == true
                && editor.UiInput.IsChecked == true && !editor.VehicleMenu.IsVisible && !editor.HudPanel.IsVisible
                && editor.Apply.IsEnabled && editor.Scroll.ActualHeight >= 32, "Compact HUD permissions");
            editor.UiDraw.IsChecked = false;
            Require(editor.UiInput.IsChecked == false && Grants().SequenceEqual(["runtime.basic", "hud.write"]), "Clear both");
            editor.UiInput.IsChecked = true;
            Require(editor.UiDraw.IsChecked == true && editor.Result == original, "Input requires drawing");
            editor.UiInput.IsChecked = false;
            Require(Grants().SequenceEqual(["runtime.basic", "hud.write", "ui.draw"]), "Drawing alone");
            editor.UiInput.IsChecked = editor.CameraWrite.IsChecked = editor.Provider.IsChecked = true;
            Require(editor.Apply.IsEnabled && Grants().SequenceEqual(["runtime.basic", "hud.write", "camera.write",
                "ui.draw", "ui.input", "services.provide"]), "Ordered permissions");
            editor.CameraWrite.IsChecked = editor.Provider.IsChecked = false;
            editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(editor.Result == original && editor.ExampleCode.Text.Contains(GameApiCatalog.UiInputExample), "Menu example");
        }
        finally { editor.Close(); }

        var build = await BuildActiveGuest() ?? throw new InvalidOperationException("Pulse Workshop build failed.");
        var info = await Task.Run(() => GuestLibrary.InspectBuild(build));
        Require(build.UiDraw && build.UiInput && build.RequiresLibrary
            && info.Permissions.SequenceEqual(["runtime.basic", "hud.write", "ui.draw", "ui.input"])
            && info.Regions.Order().SequenceEqual(["Europe", "USA"]), "Dual-region package");
        var library = new GuestLibraryWindow(this, T, "Europe", build: build);
        library.Show();
        try
        {
            var root = Directory.CreateDirectory(Path.Combine(output, "PulseLibrary", "Mods")).FullName;
            await library.LoadFolder(root);
            await CaptureLibraryWindow(library, output, "ui-review");
            Require(library.Install.IsEnabled && library.Rights.Text.Contains("(ui.draw)")
                && library.Rights.Text.Contains("(ui.input)"), "Review grants");
            await library.Apply(library.Install);
            Require(!library.Launch.IsEnabled && library.Grant.IsVisible, "Installed without grants");
            await library.Apply(library.Grant);
            await CaptureLibraryWindow(library, output, "ui-active");
            Require(library.Launch.IsEnabled && library.Disable.IsVisible, "Approved and ready for test");
        }
        finally { library.Close(); }
        File.WriteAllText(Path.Combine(output, "ui-workshop-pass.txt"), "Source / grants / build / review / approve " + build.Sha256);

        string[] Grants() => GuestLibrary.ReadPermissions(JsonNode.Parse(editor.Result)!.AsObject());
        static void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException("Pulse Workshop failed. " + step);
        }
    }
}
