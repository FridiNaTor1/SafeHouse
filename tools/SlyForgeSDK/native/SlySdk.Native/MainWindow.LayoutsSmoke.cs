using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeLayouts(string output)
    {
        var report = new List<string>();
        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException(step);
            report.Add("PASS " + step);
        }
        async Task Ready()
        {
            await Dispatcher.InvokeAsync(() => UpdateLayout(), DispatcherPriority.ApplicationIdle);
        }
        Run("language-en");
        StartProject("Layout checks", "SlyForge", true);
        WriteProject(Path.Combine(output, "LayoutChecks.slyn"), false);
        Show("overview");
        Width = 1280;
        Height = 720;
        await Ready();
        var original = TreePaneColumn.Width;
        var originalLog = Shell.RowDefinitions[4].Height;
        FillLayoutPicker(WorkspaceLayoutsMenu);
        var menu = WorkspaceLayoutsMenu.Items.OfType<MenuItem>().ToArray();
        Require(menu.Length == 10 && menu.Take(7).All(row => row.Icon != null && row.IsEnabled),
            "Seven workspaces and three reversible controls");
        menu[3].RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        await Ready();
        Require(current == "scripts" && selectedLayout?.Id == "code" && CodeEditor.IsVisible, "Code view opens from the menu");
        var text = CodeEditor.Text;
        var file = sourcePath;
        TreePaneColumn.Width = new GridLength(271);
        Shell.RowDefinitions[4].Height = new GridLength(169);
        await Ready();
        StorePaneSizes();
        var customized = settings.PaneSizes["code"];
        var store = new PreferencesStore(Path.Combine(output, "profile"));
        store.Load(out _);
        Require(store.Save(settings) == null, "Private settings saved");
        var restored = new PreferencesStore(Path.Combine(output, "profile")).Load(out var warning);
        Require(warning == null && restored.PageLayouts["scripts"] == "code" &&
            restored.PaneSizes["code"].SequenceEqual(customized), "Profile round trip with customized pane sizes");
        ChooseLayout(Presets.Single(p => p.Id == "debug"));
        await Ready();
        Require(Shell.RowDefinitions[4].ActualHeight > 180 && CodeEditor.Text == text && sourcePath == file,
            "Debug opens a larger output panel without switching tabs");
        await Capture(Path.Combine(output, "debug-1280.png"));
        Show("overview");
        await Ready();
        Require(TreePaneColumn.Width == original && Shell.RowDefinitions[4].Height == originalLog,
            "Overview retains the original layout");
        settings.PageLayouts = restored.PageLayouts;
        settings.PaneSizes = restored.PaneSizes;
        Show("scripts");
        await Ready();
        Require(selectedLayout?.Id == "code" && Math.Abs(TreePaneColumn.ActualWidth - customized[0]) < 2,
            "Returning to scripts restores pane sizes");
        ToggleEditorFocus();
        await Ready();
        Require(TreePaneColumn.ActualWidth == 0 && !OutputWorkspace.IsVisible, "Focus hides the saved sidebars");
        ToggleEditorFocus();
        await Ready();
        Require(Math.Abs(TreePaneColumn.ActualWidth - customized[0]) < 2, "Focus restores the saved layout");
        Width = 1110;
        Height = 660;
        foreach (var preset in Presets)
        {
            Run(preset.Id is "model" or "gameplay" or "debug" ? "language-nl" : "language-en");
            ChooseLayout(preset);
            await Ready();
            Require(current == preset.Page && selectedLayout?.Id == preset.Id, "Open " + preset.Id);
            Require(PreviewDock.ActualWidth >= PreviewColumn.MinWidth - 1 && PreviewDock.ActualHeight > 260 &&
                WorkspaceLayoutButton.IsVisible && WorkspaceLayoutButton.ActualWidth >= 16 &&
                Workspace.ColumnDefinitions.Sum(col => col.ActualWidth) <= Workspace.ActualWidth + 2,
                preset.Id + " fits " + (int)ActualWidth + " x " + (int)ActualHeight);
            if (preset.Page is "assets" or "textures")
            {
                foreach (var panel in new[] { AssetCategories, GalleryButtons })
                    Require(panel.Children.OfType<Button>().Where(b => b.IsVisible).Sum(b => b.ActualWidth + b.Margin.Left + b.Margin.Right)
                        <= panel.ActualWidth + 1, panel.Name + " shows every action");
                if (preset.Page == "assets") Require(!SurfaceTools.IsVisible, "Compact model view prioritizes the mesh");
            }
            if (preset.Page == "worlds" && activeInstallation != null)
            {
                Require(WorldChooser.IsVisible && LevelChoices.Items.Count > 10, "World view opens on a populated level picker");
                LevelChooserFilter.Text = "not-a-level";
                Require(LevelChoices.Items.Count == 0 && !WorldChooseEdit.IsEnabled, "No stale action on empty search");
                LevelChooserFilter.Text = "V_EXT";
                Require(LevelChoices.SelectedItem is WorldChoice { Code: "v_ext" } && WorldChooseEdit.IsEnabled,
                    "Level search by code and keyboard target");
                Require(InspectorName.Text == "v_ext", "Inspector follows the keyboard target");
                LevelChooserFilter.Clear();
                await Ready();
            }
            await Capture(Path.Combine(output, preset.Id + "-compact.png"));
        }
        settings.PaneSizes["debug"] = [999999, 1, 0, -200];
        RestoreWorkspacePreset();
        await Ready();
        Require(PreviewDock.ActualHeight > 260 && DetailPaneColumn.ActualWidth >= DetailPaneColumn.MinWidth,
            "Bad preference sizes safely fall back to defaults");
        ResetPaneSizes();
        DisableLayout();
        Require(!settings.PageLayouts.ContainsKey("scripts") && !settings.PaneSizes.ContainsKey("debug") &&
            settings.PaneSizes.ContainsKey("code") && !modified, "Reset is local to this preset and keeps the project clean");
        File.WriteAllLines(Path.Combine(output, "layouts.txt"), report);
    }
}
