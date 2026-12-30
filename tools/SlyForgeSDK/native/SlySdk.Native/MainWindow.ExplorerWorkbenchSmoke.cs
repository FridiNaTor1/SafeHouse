using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Routed events target only the test window. No game, native tools, or
    // user projects are opened. The fixture lives under the evidence folder.
    private async Task SmokeExplorerWorkbench(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        var report = Path.Combine(output, "explorer-workbench.txt");
        void Check(bool success, string label)
        {
            File.AppendAllText(report, (success ? "PASS " : "FAIL ") + label + Environment.NewLine);
            if (!success) throw new InvalidOperationException("Explorer · " + label);
        }
        void Press(UIElement target, Key key)
        {
            var input = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(target)!,
                Environment.TickCount, key) { RoutedEvent = Keyboard.PreviewKeyDownEvent };
            target.RaiseEvent(input);
            Check(input.Handled, "Routed key " + key);
        }
        async Task Shot(string name)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            UpdateLayout();
            CaptureValueForm(this, output, name + ".png");
            bool Fits(FrameworkElement element)
            {
                var p = element.TranslatePoint(new Point(), ProjectExplorerDock);
                return element.IsVisible && element.ActualWidth > 0 && p.X >= -1 && p.Y >= -1 &&
                    p.X + element.ActualWidth <= ProjectExplorerDock.ActualWidth + 1 &&
                    p.Y + element.ActualHeight <= ProjectExplorerDock.ActualHeight + 1;
            }
            Check(Fits(ExplorerSearch) && Fits(explorerQuickActions) &&
                scopeButtons.Values.All(b => Fits(b) && b.ActualWidth >= 19 && AutomationProperties.GetName(b).Length > 0) &&
                explorerQuickActions.Children.OfType<Button>().All(b => Fits(b) && b.Content is StackPanel content &&
                    content.ActualWidth + b.Padding.Left + b.Padding.Right <= b.ActualWidth + 1) &&
                (ProjectTree.IsVisible ? ProjectTree : (FrameworkElement)ExplorerResults).ActualHeight >= 72,
                $"{name} · controls fit, six accessible scopes and a usable results area");
        }

        Width = 1440;
        Height = 880;
        Run("language-en");
        Run("docs");
        await Shot("explorer-empty-en");
        var root = ProjectTree.Items.OfType<TreeViewItem>().Single();
        Check(project == null && root.Header is ExplorerEntry { Label: "No project open" } &&
            root.Items.OfType<TreeViewItem>().Any(item => item.Tag is "new") &&
            root.Items.OfType<TreeViewItem>().Any(item => item.Tag is "open") &&
            explorerAssets is { HasItems: false, Visibility: Visibility.Collapsed }, "No placeholder media or project");
        FocusExplorerSelection(root);
        Press(ProjectTree, Key.Right);
        Press(ProjectTree, Key.Down);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Check(ProjectTree.SelectedItem is TreeViewItem { Tag: "open" } && project == null &&
            current == "docs" && !OwnedWindows.OfType<Window>().Any(w => w.IsVisible), "Arrows do not open dialogs");
        var palette = CreateExplorerPalette(PaletteArea.Tools);
        palette.Query.Text = "Shader Studio";
        Check(palette.Choice?.Title == "Shader Studio", "Shader Studio in the tool palette");
        palette.Close();

        var sample = GuestShaders.Starter("Lantern", "SlyForge");
        sample.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        var folder = Path.Combine(output, "fixture-" + Guid.NewGuid().ToString("N")[..8]);
        var fixture = GuestWorkspace.CreateRecovered(sample, Path.Combine(folder, "Lantern.slyn"));
        var original = ProjectArchive.FileHash(fixture);
        Open(fixture);
        await Shot("explorer-shader-en");
        void CheckWorkspace(Button selected, Button other)
        {
            Check(!string.IsNullOrEmpty(AutomationProperties.GetItemStatus(selected)) &&
                string.IsNullOrEmpty(AutomationProperties.GetItemStatus(other)),
                "Workspace highlight follows " + sourcePath);
        }
        CheckWorkspace(ToolbarShader, ToolbarScripts);
        OpenText(GuestWorkspace.CppMain);
        CheckWorkspace(ToolbarScripts, ToolbarShader);
        OpenText(GuestShaders.Fragment);
        CheckWorkspace(ToolbarShader, ToolbarScripts);
        var shaders = explorerShaders ?? throw new InvalidOperationException("No shader group.");
        var rows = shaders.Items.OfType<TreeViewItem>().ToArray();
        Check(rows.Select(ExplorerFile).SequenceEqual(new[]
            { GuestShaders.Fragment, GuestShaders.Common, GuestShaders.Vertex, GuestShaders.Pipeline }) &&
            ShaderEditing && sourcePath == GuestShaders.Fragment && !CodeEditor.IsReadOnly,
            "Real GLSL stages, pipeline and an editable fragment");
        var actions = new ContextMenu();
        AddExplorerActions(actions, shaders);
        Check(actions.Items.OfType<MenuItem>().Any(item => item.Header is "Edit render passes"),
            "Context actions match the shader project");
        FocusExplorerSelection(rows[0]);
        Press(ProjectTree, Key.Down);
        Check(ProjectTree.SelectedItem == rows[1] && sourcePath == GuestShaders.Fragment,
            "Cursor and active document remain independent");
        Press(ProjectTree, Key.Enter);
        Check(sourcePath == GuestShaders.Common, "Enter opens the highlighted source");
        Press(ProjectTree, Key.Space);
        ChooseExplorerScope(ExplorerScope.Pinned);
        Check(ExplorerResults.Items.Count == 1 && ExplorerResults.SelectedItem is ExplorerResult selectedResult &&
            ExplorerFile(selectedResult.Node) == GuestShaders.Common, "Space pins only the selected shader file");
        Press(ExplorerResults, Key.Escape);
        ExplorerSearch.Text = "@sfShade";
        Check(ExplorerResults.SelectedItem is ExplorerResult { Header.Label: "sfShade", Line: > 0 },
            "GLSL symbol lookup");
        ExplorerSearch.Text = @"src\post.frag:4";
        Check(ExplorerResults.Items.Count == 1, "Exactly one path match across the tree");
        Press(ExplorerSearch, Key.Enter);
        Check(sourcePath == GuestShaders.Fragment && CodeEditor.TextArea.Caret.Line == 4, "Path and line jump");
        Run("docs");
        explorerShaderButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Check(ShaderEditing && projectPath == fixture && !CodeEditor.IsReadOnly, "Shaders shortcut reuses the active project");

        Width = MinWidth;
        Height = MinHeight;
        TreePaneColumn.Width = new GridLength(TreePaneColumn.MinWidth);
        settings.FontSize = 16;
        Run("language-nl");
        await Shot("explorer-small-nl");
        var activeTab = ScriptTabItems.Items.OfType<SourceTab>().Single(tab => tab.IsActive);
        var header = ScriptTabItems.ItemContainerGenerator.ContainerFromItem(activeTab) as FrameworkElement
            ?? throw new InvalidOperationException("Missing active file tab.");
        var left = header.TranslatePoint(new Point(), ScriptTabs).X;
        Check(activeTab.Value == GuestShaders.Fragment && header.IsVisible && header.ActualWidth > 20 &&
            left >= -1 && left + header.ActualWidth <= ScriptTabs.ViewportWidth + 1,
            "The complete active tab stays visible after shrinking and switching to Dutch");
        if (ScriptTabs.HorizontalOffset > 1)
        {
            var offset = ScriptTabs.HorizontalOffset;
            ScriptTabs.ScrollToLeftEnd();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(ScriptTabs.HorizontalOffset < 1, "Manual tab scrolling is not overridden");
            ScriptTabs.ScrollToHorizontalOffset(offset);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        }
        Check(ExplorerSearchHint.Text == "Zoek" && ExplorerSearch.ActualWidth > 55 &&
            explorerShaders?.Items.Count == 4 && explorerPinned.Contains(GuestShaders.Common),
            "Small window and Dutch labels preserve selection data");
        ExplorerSearch.Text = "no-such-file-581";
        await Shot("explorer-empty-search-nl");
        Check(!ExplorerResults.HasItems && ExplorerMatches.IsVisible && ExplorerReset.IsVisible, "Empty results can be cleared");
        ExplorerReset.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Check(ExplorerSearch.Text == "" && ProjectTree.Visibility == Visibility.Visible &&
            ProjectArchive.FileHash(fixture) == original && !modified, "Reset restores the tree without changing the source");
    }
}
