using System.IO;
using System.IO.Compression;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeProjectCreation(string output)
    {
        Run("language-en");
        var kinds = ModKinds();
        if (kinds[0].Id != "custom" || !kinds.Any(kind => kind.Id == "gadgets"))
            throw new InvalidOperationException("The new-project dialog is missing Custom or Gadget.");
        CreateModProject("Quick mod", "SlyForge", kinds[0]);
        Run("scripts");
        if (current != "scripts" || scene.Count != 0 || ProjectScriptPaths().Length != 0
            || !NewSourceButton.IsVisible || !CodeEditor.IsReadOnly)
            throw new InvalidOperationException("A Custom project did not open an empty, actionable script workspace.");

        var root = (TreeViewItem)ProjectTree.Items[0];
        var menu = root.Items.OfType<TreeViewItem>().Select(item => item.ContextMenu).Single(item => item is not null)!;
        if (menu.Items.Count < 6 || (menu.Items[0] as MenuItem)?.Header?.ToString() != "New Lua source…"
            || (menu.Items[2] as MenuItem)?.Header?.ToString() != "New C++ source…")
            throw new InvalidOperationException("The Scripts folder is missing its source-creation actions.");
        await CreateWithMenu((MenuItem)menu.Items[0], "Canal.lua");
        await CreateWithMenu((MenuItem)menu.Items[2], "CanalNative.cpp");
        if (sourcePath != "native/CanalNative.cpp" || CodeEditor.SyntaxHighlighting is null
            || !project!.Entries.ContainsKey("scripts/Canal.lua"))
            throw new InvalidOperationException("Lua and C++ source did not open with valid project paths and C++ coloring.");
        CodeEditor.Text = "constexpr int kVeniceRecord = 3;\n";
        Validate();
        if (lastValidationPassed != true) throw new InvalidOperationException("Validation interpreted C++ source as JSON.");
        await Capture(Path.Combine(output, "cpp-source.png"));
        var projectFile = Path.Combine(output, "Quick Mod.slyn");
        WriteProject(projectFile, false);
        Open(projectFile);
        if (project?.Category != "custom" || project.ReadText("native/CanalNative.cpp") != "constexpr int kVeniceRecord = 3;\n")
            throw new InvalidOperationException("The portable project lost the custom category or C++ text.");

        CreateModProject("Quick Venice", "SlyForge", kinds.Single(kind => kind.Id == "lua"));
        var package = Path.Combine(output, "Quick Venice.sly3mod");
        await SafeHouseLuaMods.Build(project!, activeInstallation, [], new Dictionary<string, byte[]>(), package);
        using var zip = ZipFile.OpenRead(package);
        using var manifest = zip.GetEntry("mod.json")!.Open();
        if (JsonNode.Parse(manifest)?["category"]?.GetValue<string>() != "lua" || zip.GetEntry("scripts/main.lua") is null)
            throw new InvalidOperationException("The Lua mod starter and its category did not reach the playable export.");
        File.WriteAllText(Path.Combine(output, "project-creation-pass.txt"),
            "PASS · empty custom project · real Scripts context menu · editable Lua and C++ source · portable category metadata · playable Lua starter package");

        async Task CreateWithMenu(MenuItem item, string name)
        {
            var accept = Dispatcher.InvokeAsync(() =>
            {
                var dialog = Application.Current.Windows.OfType<Window>().Single(window => window.Title == "New source file");
                var fields = (StackPanel)dialog.Content;
                fields.Children.OfType<TextBox>().Single().Text = name;
                fields.Children.OfType<Button>().Single(button => button.IsDefault).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }, DispatcherPriority.ApplicationIdle);
            item.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            await accept.Task;
        }
    }
}
