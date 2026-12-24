using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeWorkbench(string output, string? projectFile)
    {
        Run("language-en");
        Run("validate");
        CheckOutput("WarningsTab", 1);
        OutputPane.Clear();

        if (projectFile is not null) Open(projectFile);
        else StartProject("Harbor Workshop", "SlyForge SDK", true);
        Run("overview");
        if (project is not { } archive || !OverviewPane.IsVisible || PreviewDock.IsVisible)
            throw new InvalidOperationException("The Project Overview did not replace the other workbench panels.");
        if (installedGames.FirstOrDefault(game => archive.Regions.Contains(game.Region)) is { } target) UseInstallation(target);

        var oldJson = archive.ReadText(ScriptFiles[2]);
        var hasJson = archive.Entries.ContainsKey(ScriptFiles[2]);
        archive.SetText(ScriptFiles[2], "{");
        Run("validate");
        if (lastValidationPassed != false) throw new InvalidOperationException("Invalid JSON passed validation.");
        CheckOutput("ErrorsTab", 1);
        if (hasJson) archive.SetText(ScriptFiles[2], oldJson);
        else archive.Entries.Remove(ScriptFiles[2]);
        OutputPane.Clear();

        Run("validate");
        if (lastValidationPassed != true) throw new InvalidOperationException("The project did not validate after restoring its source.");
        CheckOutput("BuildTab", 1);
        var query = (TextBox)OutputPane.FindName("Query");
        query.Text = "Validation passed";
        CheckOutput("FindTab", 1);
        query.Clear();
        CheckOutput("FindTab", 0);

        var package = Path.Combine(output, "workbench-smoke.sly3mod");
        WriteProject(package, true);
        if (lastPackageExport != package || ProjectArchive.Load(package).Entries.ContainsKey("editor/session.json"))
            throw new InvalidOperationException("The overview reported an invalid export.");
        CheckOutput("BuildTab", 2);

        Width = 1510;
        Height = 900;
        await Capture(Path.Combine(output, "project-overview.png"));
        Width = 1280;
        Height = 720;
        await Capture(Path.Combine(output, "project-overview-1280.png"));

        Run("assets");
        Run("overview");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var sceneAction = FindButton(OverviewPane, "scene")
            ?? throw new InvalidOperationException("The scene module action is missing.");
        sceneAction.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (current != "scene" || OverviewPane.IsVisible || !PreviewDock.IsVisible || !InspectorDock.IsVisible)
            throw new InvalidOperationException("The scene module did not restore the editor panels.");
        if (!BrowserColumn.Width.IsAbsolute || BrowserColumn.Width.Value != 184)
            throw new InvalidOperationException("The scene inherited the wider asset library layout.");
        Run("focus-editor");
        Run("overview");
        if (!OverviewPane.IsVisible || Shell.RowDefinitions[4].Height.Value <= 0 || restoreWorkspaceLayout is not null)
            throw new InvalidOperationException("Returning from the focused viewport did not restore the overview layout.");

        await SmokeScriptWorkbench(output);
        File.WriteAllText(Path.Combine(output, "workbench-smoke-pass.txt"),
            "PASS · project overview actions · real export · log filters · script search, symbols and references · Lua import and validation · focus restoration");

        void CheckOutput(string tab, int expected)
        {
            ((RadioButton)OutputPane.FindName(tab)).IsChecked = true;
            if (((ListBox)OutputPane.FindName("Entries")).Items.Count != expected)
                throw new InvalidOperationException($"Unexpected entries in {tab}.");
        }
    }

    private async Task SmokeScriptWorkbench(string output)
    {
        StartProject("Harbor Workshop", "SlyForge SDK", false);
        OutputPane.Clear();
        Run("scripts");
        if (sourcePath != ScriptFiles[0] || SymbolRows.Items.Count < 3 || ScriptTabItems.Items.Count != 3)
            throw new InvalidOperationException("The script workspace did not open the project sources and symbols.");
        BrowserQuery.Text = "new_state";
        if (ScriptFilesList.Items.Count != 2) throw new InvalidOperationException("Search did not find both uses of the sample function.");
        ScriptFilesList.SelectedIndex = 1;
        if (ScriptFilesList.SelectedItem is not BrowserItem hit || CodeEditor.TextArea.Caret.Line != hit.Line)
            throw new InvalidOperationException("Script search did not navigate to the correct line.");
        SymbolQuery.Text = "new_state";
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (SymbolRows.Items.Count != 1 || !SymbolDetails.IsVisible || SymbolReferences.Items.Count != 2)
        {
            await Capture(Path.Combine(output, "script-editor-failure.png"));
            throw new InvalidOperationException(
                $"The symbol filter returned {SymbolRows.Items.Count} symbols, {SymbolReferences.Items.Count} locations and details visibility {SymbolDetails.IsVisible}.");
        }
        SymbolReferences.SelectedIndex = 0;
        if (SymbolReferences.SelectedItem is not BrowserItem reference || CodeEditor.TextArea.Caret.Line != reference.Line)
            throw new InvalidOperationException("The source occurrence did not navigate to its line.");

        var file = Path.Combine(output, "Objective.lua");
        File.WriteAllText(file, "local Objective = {}\nfunction Objective.read(state)\n    return state.current\nend\nreturn Objective");
        ImportScriptSource(file);
        const string imported = "scripts/Objective.lua";
        if (project is not { } archive || !archive.Entries.ContainsKey(imported) || sourcePath != imported || ScriptTabItems.Items.Count != 4)
            throw new InvalidOperationException("Imported Lua did not reach the project and document tabs.");
        var source = archive.ReadText(imported);
        CodeEditor.Document.Insert(CodeEditor.Document.TextLength, "\n-- Draft note");
        CodeEditor.CaretOffset = CodeEditor.Document.TextLength;
        var offset = CodeEditor.CaretOffset;
        OpenText(ScriptFiles[1]);
        OpenText(imported);
        if (CodeEditor.CaretOffset != offset || !CodeEditor.CanUndo)
            throw new InvalidOperationException("Changing tabs lost the caret or undo history.");
        Run("undo");
        if (archive.ReadText(imported) != source) throw new InvalidOperationException("Undo did not update the project archive.");
        archive.SetText(imported, "local function incomplete(");
        Run("validate");
        var error = (ListBox)OutputPane.FindName("Entries");
        ((RadioButton)OutputPane.FindName("ErrorsTab")).IsChecked = true;
        if (lastValidationPassed != false || error.Items.Count != 1)
            throw new InvalidOperationException("Validation missed the extra Lua file.");
        archive.SetText(imported, source);
        OutputPane.Clear();
        Run("validate");
        if (lastValidationPassed != true) throw new InvalidOperationException("The imported Lua source remained invalid.");
        ((RadioButton)OutputPane.FindName("BuildTab")).IsChecked = true;
        OpenText(ScriptFiles[0]);
        BrowserQuery.Text = "new_state";
        SymbolQuery.Clear();
        SymbolRows.SelectedItem = SymbolRows.Items.Cast<CodeSymbol>().Single(symbol => symbol.Name == "new_state");
        await Capture(Path.Combine(output, "script-editor-1280.png"));
        Width = 1510;
        Height = 900;
        await Capture(Path.Combine(output, "script-editor.png"));
        Run("focus-editor");
        if (BrowserDock.IsVisible || InspectorDock.IsVisible || !CodeEditor.IsVisible)
            throw new InvalidOperationException("Expanding the script editor did not leave the document visible.");
        Run("focus-editor");
        if (!BrowserDock.IsVisible || !InspectorDock.IsVisible)
            throw new InvalidOperationException("The search and symbol panels did not return after focus mode.");
    }

    private static Button? FindButton(DependencyObject parent, object tag)
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++)
        {
            var child = VisualTreeHelper.GetChild(parent, i);
            if (child is Button button && Equals(button.Tag, tag)) return button;
            if (FindButton(child, tag) is { } nested) return nested;
        }
        return null;
    }
}
