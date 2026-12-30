using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeExplorer(string output)
    {
        Width = 1280;
        Height = 760;
        Run("language-en");
        var file = GuestWorkspace.Create(Path.GetFullPath(Path.Combine(output, "CPlus", "Harbor.slyn")));
        Open(file);
        await SmokeExplorerPalette(output);
        ExplorerSearch.Text = "include message";
        if (ExplorerResults.Items.Count != 1 || ExplorerResults.SelectedItem is not ExplorerResult header)
            throw new InvalidOperationException("Header search failed.");
        await Capture(Path.Combine(output, "explorer-search.png"));
        OpenExplorerResult(header);
        if (sourcePath != "include/message.hpp" || CodeEditor.IsReadOnly)
            throw new InvalidOperationException("Header did not open.");
        var menu = new ContextMenu();
        AddExplorerFileActions(menu, sourcePath, true);
        if (menu.Items.Count < 4) throw new InvalidOperationException("Missing source commands.");
        ToggleExplorerFolders(ExplorerCollapse, new RoutedEventArgs());
        OpenText("src/main.cpp");
        if (ProjectTree.SelectedItem is not TreeViewItem active || !Equals(active.Tag, ScriptFileAction + "src/main.cpp")
            || LogicalTreeHelper.GetParent(active) is not TreeViewItem { IsExpanded: true })
            throw new InvalidOperationException("Failed to synchronize editor and tree.");
        SetExplorerExpansion(true);
        await Capture(Path.Combine(output, "explorer-guest.png"));
        ExplorerSearch.Text = "Wasm.md";
        if (ExplorerResults.SelectedItem is not ExplorerResult wasm) throw new InvalidOperationException("WASM documentation missing.");
        OpenExplorerResult(wasm);
        if (current != "docs" || helpChapter != "Wasm") throw new InvalidOperationException("WASM chapter did not open.");

        Run("language-nl");
        CreateModProject("Canal Coupe", "Explorer", ModKinds().Single(k => k.Id == "rc-vehicle"));
        if (scene.Count == 0) throw new InvalidOperationException("Vehicle missing from scene.");
        SelectExplorerSceneItem(scene[0]);
        int count = scene.Count;
        DuplicateSceneObject(scene[0]);
        if (explorerScene!.Items.Count != count + 1) throw new InvalidOperationException("Duplicate not in tree.");
        ChangeHistory(false);
        if (explorerScene.Items.Count != count) throw new InvalidOperationException("Undo not reflected in tree.");
        ExplorerSearch.Text = "data/vehicles VehicleSettings";
        if (ExplorerResults.SelectedItem is not ExplorerResult settingsFile) throw new InvalidOperationException("Settings search failed.");
        OpenExplorerResult(settingsFile);
        if (sourcePath != SafeHouseVehicleAppearance.SettingsPath) throw new InvalidOperationException("Nested JSON did not open.");
        ExplorerSearch.Text = ".glb";
        var car = ExplorerResults.Items.OfType<ExplorerResult>().Single(r => r.Node.Tag is ExplorerAsset);
        OpenExplorerResult(car);
        if (AssetTiles.SelectedItem is not BrowserItem { FromProject: true } asset ||
            car.Node.Tag is not ExplorerAsset model || asset.Value != model.Path)
            throw new InvalidOperationException("Project GLB did not open.");
        var modelMenu = new ContextMenu();
        AddExplorerActions(modelMenu, car.Node);
        if (modelMenu.Items.Count < 5) throw new InvalidOperationException("Missing editable model commands.");
        await Capture(Path.Combine(output, "explorer-model.png"));
        var assets = CreateExplorerPalette(PaletteArea.Assets);
        assets.Query.Text = model.Path;
        if (assets.Choice is not { Area: PaletteArea.Assets } result)
            throw new InvalidOperationException("The selected model was missing from asset search.");
        Show("scripts");
        result.Execute();
        if (AssetTiles.SelectedItem is not BrowserItem reopened || reopened.Value != model.Path)
            throw new InvalidOperationException("Asset search failed to open the selected model.");
        assets.Close();
        File.WriteAllText(Path.Combine(output, "explorer-pass.txt"), "Header, search, source actions, selection sync, WASM handbook, scene duplicate/undo, nested JSON, GLB and model commands passed.");
    }

    private async Task SmokeExplorerPalette(string output)
    {
        var file = projectPath;
        var source = CodeEditor.Text;
        var picker = CreateExplorerPalette();
        picker.ShowActivated = false;
        picker.Show();
        try
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            CaptureValueForm(picker, output, "explorer-palette-en.png");
            foreach (var query in new[] { "world seed", "Blender VFX", "keyframe skeleton", "model UV" })
            {
                picker.Query.Text = query;
                if (picker.Choice?.Area != PaletteArea.Tools)
                    throw new InvalidOperationException("Missing authoring command · " + query);
            }
            picker.Query.Text = @"include\message.hpp";
            if (picker.Choice?.Title != "message.hpp") throw new InvalidOperationException("Backslash path lookup failed.");
            picker.Query.Text = "@sly_mod_update";
            if (picker.Choice is not { Title: "sly_mod_update" } symbol)
                throw new InvalidOperationException("Missing local symbol.");
            symbol.Execute();
            if (!CodeEditor.Document.GetText(CodeEditor.Document.GetLineByNumber(CodeEditor.TextArea.Caret.Line)).Contains("sly_mod_update"))
                throw new InvalidOperationException("Incorrect symbol jump.");
            picker.Query.Text = "no-such-result.zz123";
            if (picker.OpenButton.IsEnabled || !picker.Empty.IsVisible)
                throw new InvalidOperationException("Empty state allowed activation.");
            picker.ResetFilters.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (!picker.OpenButton.IsEnabled || picker.Query.Text != "") throw new InvalidOperationException("Filter reset failed.");
        }
        finally { picker.Close(); }
        if (file != projectPath || source != CodeEditor.Text) throw new InvalidOperationException("Searching changed the source.");

        var select = Dispatcher.InvokeAsync(() =>
        {
            var dialog = OwnedWindows.OfType<ExplorerPalette>().Single(w => w.IsVisible);
            try
            {
                dialog.Query.Text = "src/main.cpp:2";
                if (dialog.Choice?.Title != "main.cpp") throw new InvalidOperationException("Missing source file.");
                dialog.OpenButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }
            finally { if (dialog.IsVisible) dialog.Close(); }
        }, DispatcherPriority.ApplicationIdle);
        FindWorkspaceCommand();
        await select.Task;
        if (sourcePath != "src/main.cpp" || CodeEditor.TextArea.Caret.Line != 2)
            throw new InvalidOperationException("Line navigation failed.");
        Run("language-nl");
        var compact = CreateExplorerPalette(PaletteArea.Starters);
        compact.ShowActivated = false;
        compact.Width = 385;
        compact.Height = 435;
        compact.FontSize = 16;
        compact.Show();
        try
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (compact.Results.Items.Count < ObjectSamples.All.Length + ComponentBuilderWindow.Presets(T).Length ||
                compact.Results.Items.OfType<PaletteItem>().Any(item => item.Area != PaletteArea.Starters) ||
                compact.Results.ActualHeight < 110 || !compact.OpenButton.IsVisible ||
                compact.OpenButton.TranslatePoint(new Point(compact.OpenButton.ActualWidth, 0), compact).X > compact.ActualWidth)
                throw new InvalidOperationException("Compact starter layout or filter failed.");
            CaptureValueForm(compact, output, "explorer-starters-nl.png");
            compact.Query.Text = "Tide Runner";
            if (compact.Choice?.Title != "Tide Runner") throw new InvalidOperationException("Sample lookup failed.");
            var examples = new GameExamplesView(this, null, CancellationToken.None);
            examples.SelectStarter("object.ship");
            if (examples.Selected?.Card.Title != "Tide Runner" || examples.Browser.PreviewModel.Children.Count != 1)
                throw new InvalidOperationException("Starter shortcut did not select the 3D sample.");
            examples.Browser.Close();
        }
        finally { compact.Close(); }
        Run("language-en");
        File.WriteAllText(Path.Combine(output, "palette-pass.txt"),
            "Tools, symbols, source lines, paths, starter selection, 3D preview, EN/NL and compact layout passed.");
    }
}
