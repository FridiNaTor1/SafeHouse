using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeAuthoringNavigation(string output)
    {
        Width = 1280;
        Height = 720;
        Run("language-en");
        StartProject("Authoring navigation", "SlyForge", demo: false, includeSourceExamples: false);
        Run("scripts");
        if (!ScriptStartView.IsVisible || CodeEditor.IsVisible || ScriptPreviewPane.IsVisible)
            throw new InvalidOperationException("The empty scripts workspace did not offer starter actions.");
        await Capture(Path.Combine(output, "scripts-start.png"));
        Run("language-nl");
        if ((string?)ScriptHudPreset.Content != "HUD-bericht maken…")
            throw new InvalidOperationException("The open Scripts starter did not follow the UI language.");
        Run("language-en");

        ScriptStarter.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!CodeEditor.IsVisible || !CodeEditor.Text.Contains("on_world_ready", StringComparison.Ordinal) || ScriptPreviewPane.IsVisible)
            throw new InvalidOperationException("The working Lua starter did not open from the empty workspace.");
        var source = CodeEditor.Text;
        var root = ProjectTree.Items.OfType<TreeViewItem>().Single();
        var api = root.Items.OfType<TreeViewItem>().SelectMany(folder => folder.Items.OfType<TreeViewItem>())
            .Single(item => (string?)item.Tag == "help-api");
        api.IsSelected = true;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (!HandbookView.IsVisible || CodeEditor.IsVisible || InspectorDock.IsVisible || firstHandbookExample is null)
            throw new InvalidOperationException("Opening API documentation from Project Explorer failed.");
        await Capture(Path.Combine(output, "api-reader.png"));
        Run("language-nl");
        if (displayedHandbook is not { Chapter: "API", Language: "nl" } || !HandbookView.IsVisible)
            throw new InvalidOperationException("Switching the API guide language did not retain the chapter.");
        Run("scripts");
        if (CodeEditor.Text != source || !InspectorDock.IsVisible)
            throw new InvalidOperationException("Returning from the API guide did not restore the script workspace.");

        Run("browse-worlds");
        if (activeInstallation is { } game && (gameLevelsTree is not { IsExpanded: true }
            || gameLevelsTree.Items.OfType<TreeViewItem>().Count(item => item.Tag is SafeHouseInstallations.World) != game.Worlds.Count
            || BrowserDock.IsVisible))
            throw new InvalidOperationException("Project Explorer does not contain the full linked level list.");
        await Capture(Path.Combine(output, "worlds-project-explorer.png"));
        File.WriteAllText(Path.Combine(output, "authoring-navigation-pass.txt"),
            "PASS · empty script actions · genuine Lua starter · hidden script preview · API via Project Explorer · live EN/NL · source preserved · level navigation in Explorer");
    }
}
