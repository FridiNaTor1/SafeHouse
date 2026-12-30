using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeShaderExplorer(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        static void Need(bool condition, string message)
        {
            if (!condition) throw new InvalidDataException("Shader Explorer · " + message);
        }
        void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        ExplorerResult Find(string term)
        {
            ExplorerSearch.Text = term;
            Need(ExplorerResults.Items.Count == 1, term + " · " + ExplorerResults.Items.Count);
            return (ExplorerResult)ExplorerResults.Items[0];
        }
        void CheckFocused(int files, int extras)
        {
            Need(ShaderExplorerOnly && shaderExplorerSwitch.IsVisible && !explorerQuickActions.IsVisible &&
                !scopeButtons[ExplorerScope.Worlds].IsVisible && !scopeButtons[ExplorerScope.Sdk].IsVisible &&
                worldTreeFolder == null && explorerAssets == null && explorerScene == null, "unrelated controls");
            var root = (TreeViewItem)ProjectTree.Items[0];
            var entries = root.Items.OfType<TreeViewItem>().SelectMany(group => group.Items.OfType<TreeViewItem>()).ToArray();
            Need(entries.Length == files + extras && entries.Count(row => GuestShaders.Source(ExplorerFile(row))) == files &&
                entries.Count(row => row.Tag is ShaderExplorerItem) == extras, "inventory");
            ExplorerSearch.Text = "main.cpp";
            Need(!ExplorerResults.HasItems, "unrelated C++ in results");
            ExplorerSearch.Clear();
        }

        Width = 1280;
        Height = 760;
        var folder = Path.GetFullPath(Path.Combine(output, "explorer-" + Guid.NewGuid().ToString("N")[..8]));
        var starter = ReadShaderSample(ShaderSample(StudioLookTitle) ?? throw new FileNotFoundException(StudioLookTitle));
        var v2 = GuestWorkspace.CreateRecovered(starter.Snapshot(), Path.Combine(folder, "v2", "Shader.slyn"));
        var v1 = starter.Snapshot();
        v1.Entries.Remove(GuestShaders.Pipeline);
        var simple = GuestWorkspace.CreateRecovered(v1, Path.Combine(folder, "v1", "Shader.slyn"));
        var regular = GuestWorkspace.Create(Path.Combine(folder, "other", "Other.slyn"));
        string trace = Path.Combine(output, "explorer-stages.txt");
        void Step(string name) => File.AppendAllText(trace, $"{name} · {ShaderSurface.ActualWidth}×{ShaderSurface.ActualHeight} · {InspectorScroll.ViewportWidth}×{InspectorScroll.ViewportHeight}\n");
        var language = settings.Language;
        try
        {
            foreach (var lang in new[] { "nl", "en" })
            {
                settings.Language = lang;
                Open(v2);
                Step(lang + " open");
                await Dispatcher.InvokeAsync(UpdateLayout, DispatcherPriority.ApplicationIdle);
                CheckFocused(4, 0);
                Step("shader files");
                if (activeInstallation == null)
                    Need(StageBrowse.IsVisible && StageBrowse.IsEnabled && !StageWorld.IsVisible &&
                        !StageStart.IsVisible && !StageShot.IsVisible, "choose files instead of empty lists");
                Need(((TextBlock)shaderExplorerSwitch.Content).Text == T("Volledig project", "Full project"),
                    "localized switch");
                Click(ShaderPreviewButton);
                OpenExplorerResult(Find("src/common.glsl"));
                Need(sourcePath == GuestShaders.Common && CodeEditor.IsVisible, "source from preview");
                OpenExplorerResult(Find("src/post.frag:2"));
                Need(sourcePath == GuestShaders.Fragment, "fragment from line search");
                var module = StudioModules.First();
                Step("source navigation");
                UseStudioModule(module, _ => true);
                var result = Find(module.Key);
                ExplorerSearch.Clear();
                bool opened = false;
                OpenShaderExplorerItem((ShaderExplorerItem)result.Node.Tag, editor =>
                    opened = Equals(editor.Libraries.SelectedItem, module.Key) && editor.Source.Text == module.Source);
                Need(opened, "library selection");
                Step("GLSL library");
                const string image = GuestShaderImages.Sky;
                CommitShaderPicture(image, new byte[GuestShaderImages.Bytes(image)]);
                CheckFocused(4, 2);
                ChooseExplorerScope(ExplorerScope.Assets);
                var picture = Find("sky.rgb");
                shaderAssets!.Pictures.IsExpanded = false;
                OpenExplorerResult(picture);
                Step("image");
                await Dispatcher.InvokeAsync(UpdateLayout, DispatcherPriority.ApplicationIdle);
                Need(shaderAssets.Pictures.IsExpanded && shaderAssets.Rows[image].Preview.Source != null,
                    "image inspector");
                ChooseExplorerScope(ExplorerScope.Project);
                await Capture(Path.Combine(output, "shader-explorer-" + lang + ".png"));
                Step("screenshot");
                Click(ShaderUndo);
                CheckFocused(4, 1);
                Click(ShaderUndo);
                CheckFocused(4, 0);
                Click(ShaderRedo);
                CheckFocused(4, 1);
                Click(ShaderUndo);
                Click(shaderExplorerSwitch);
                Need(!ShaderExplorerOnly && explorerQuickActions.IsVisible && worldTreeFolder != null, "full project");
                Click(shaderExplorerSwitch);
                CheckFocused(4, 0);
                Click(shaderExplorerSwitch);
                Open(simple);
                CheckFocused(3, 0);
                Open(regular);
                Need(!ShaderExplorerOnly && !shaderExplorerSwitch.IsVisible && explorerQuickActions.IsVisible &&
                    scopeButtons[ExplorerScope.Worlds].IsVisible && scopeButtons[ExplorerScope.Sdk].IsVisible &&
                    worldTreeFolder != null && explorerShaders == null, "leaked shader mode");
                OpenExplorerResult(Find("include message"));
                Need(sourcePath == "include/message.hpp", "ordinary source");
            }
        }
        finally { settings.Language = language; }
        File.WriteAllText(Path.Combine(output, "shader-explorer-pass.txt"),
            "NL + EN. v1/v2 inventory, source and line search, module dialog, picture inspector, undo/redo, full project, ordinary C++.");
    }
}
