using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Embedded libraries and RGB data are not editable script paths.
    private sealed record ShaderExplorerItem(string Path);
    private string[] shaderExplorerItems = [];
    private bool shaderShowProject;
    private bool ShaderExplorerProject => project != null && IsGuestProject && GuestShaders.Present(project);
    private bool ShaderExplorerOnly => !shaderShowProject && ShaderExplorerProject;
    private string ExplorerTitle => ShaderExplorerOnly ? "Shaders" : T("Projectverkenner", "Project Explorer");
    private readonly Button shaderExplorerSwitch = new() { Margin = new Thickness(4), Padding = new Thickness(4) };

    private void ConfigureShaderExplorer()
    {
        bool focused = ShaderExplorerOnly;
        explorerQuickActions.Visibility = focused ? Visibility.Collapsed : Visibility.Visible;
        shaderExplorerSwitch.Visibility = ShaderExplorerProject ? Visibility.Visible : Visibility.Collapsed;
        var title = focused ? T("Volledig project", "Full project") : T("Alleen shaders", "Shaders only");
        shaderExplorerSwitch.Content = new TextBlock { Text = title, TextWrapping = TextWrapping.Wrap };
        AutomationProperties.SetName(shaderExplorerSwitch, title);
        AutomationProperties.SetAutomationId(shaderExplorerSwitch, "ShaderExplorerSwitch");
        foreach (var (scope, button) in scopeButtons)
            button.Visibility = focused && scope is ExplorerScope.Worlds or ExplorerScope.Sdk
                ? Visibility.Collapsed : Visibility.Visible;
        var image = scopeLabels[ExplorerScope.Assets].Icon;
        image.Data = (System.Windows.Media.Geometry)FindResource(focused ? "TextureIcon" : "MeshIcon");
    }

    private void ToggleShaderExplorer()
    {
        if (!ShaderExplorerProject) return;
        shaderShowProject = !shaderShowProject;
        explorerScope = ExplorerScope.Project;
        ExplorerSearch.Clear();
        UpdateTree();
    }

    private static string[] ShaderExplorerPaths(ProjectArchive archive, IEnumerable<string> libraries) =>
        libraries.Concat(GuestShaderImages.Paths.Where(archive.Entries.ContainsKey)).ToArray();

    private void SyncShaderExplorer(ProjectArchive archive, IEnumerable<string> libraries)
    {
        if (!ShaderExplorerOnly || updatingProjectTree || project != archive || explorerSession != projectSession) return;
        // A slider edit changes the pipeline, but almost never its inventory.
        if (!shaderExplorerItems.SequenceEqual(ShaderExplorerPaths(archive, libraries))) UpdateTree();
    }

    private void BuildShaderExplorer(ProjectArchive archive,
        Func<string, string, string, string, ExplorerScope, bool, TreeViewItem> group)
    {
        IEnumerable<string> keys = [];
        if (HasPipeline(archive))
        {
            try { keys = GuestShaderPipeline.Libraries(GuestShaderPipeline.Parse(archive.ReadText(GuestShaders.Pipeline))).Keys; }
            catch (InvalidDataException) { /* Keep pipeline.json available for repairs. */ }
        }
        shaderExplorerItems = ShaderExplorerPaths(archive, keys);
        TreeViewItem? modules = null, pictures = null;
        foreach (string path in shaderExplorerItems)
        {
            bool image = GuestShaderImages.IsImage(path);
            var folder = image
                ? pictures ??= group("shader-images", T("Afbeeldingen", "Images"), "TextureIcon",
                    "ExplorerAssetBrush", ExplorerScope.Assets, true)
                : modules ??= group("shader-modules", T("GLSL-modules", "GLSL modules"), "ExplorerLayerIcon",
                    "Warning", ExplorerScope.Code, true);
            var module = StudioModules.FirstOrDefault(m => m.Key == path);
            var description = image ? (path == GuestShaderImages.Sky ? T("Lucht", "Sky") : T("Water", "Water"))
                : module != null ? T(module.Nl, module.En) : T("Eigen module", "Custom module");
            var location = image ? path : GuestShaders.Pipeline + " · " + path;
            var node = ExplorerNode(Path.GetFileName(path), image ? "TextureIcon" : "CodeIcon",
                tooltip: description + "\n" + location, color: image ? "ExplorerAssetBrush" : "ExplorerCodeBrush");
            node.Tag = new ShaderExplorerItem(path);
            AutomationProperties.SetName(node, description + " · " + path);
            folder.Items.Add(node);
        }
        if (modules != null) ExplorerGroupHeader(modules, modules.Items.Count.ToString());
        if (pictures != null) ExplorerGroupHeader(pictures, pictures.Items.Count.ToString());
        scopeButtons[ExplorerScope.Assets].Visibility = pictures != null ? Visibility.Visible : Visibility.Collapsed;
        if (pictures == null && explorerScope == ExplorerScope.Assets) explorerScope = ExplorerScope.Project;
        FitExplorerControls();
    }

    private void ShowShaderExplorerSource(string path)
    {
        OpenText(path);
        if (ShaderEditing && sourcePath == path) RevealShaderCode();
    }

    private bool NavigateShaderExplorer(TreeViewItem item)
    {
        if (!ShaderExplorerOnly) return false;
        if (item.Tag is string source && source.StartsWith(ScriptFileAction, StringComparison.Ordinal)
            && GuestShaders.Source(source[ScriptFileAction.Length..]))
        {
            Try(() => ShowShaderExplorerSource(source[ScriptFileAction.Length..]));
            return true;
        }
        if (item.Tag is not ShaderExplorerItem entry) return false;
        // Do not open a modal window in the middle of WPF's selection change.
        int session = projectSession;
        Dispatcher.InvokeAsync(() =>
        {
            if (session == projectSession && ShaderExplorerOnly && item.IsSelected)
                Try(() => OpenShaderExplorerItem(entry));
        }, DispatcherPriority.Background);
        return true;
    }

    private void OpenShaderExplorerItem(ShaderExplorerItem item, Action<ShaderLibraryEditor>? probe = null)
    {
        if (!ShaderExplorerOnly || !shaderExplorerItems.Contains(item.Path)) return;
        if (!ShaderEditing) OpenText(GuestShaders.Pipeline);
        if (!ShaderEditing || shaderAssets is not { } ui) return;
        if (!GuestShaderImages.IsImage(item.Path))
        {
            OpenShaderLibraries(item.Path, probe: probe);
            return;
        }
        ui.Pictures.IsExpanded = true;
        var row = ui.Rows[item.Path];
        row.Drop.Focus();
        row.Title.BringIntoView();
    }

    private void ShowShaderExplorerMenu(Button target)
    {
        var menu = new ContextMenu { PlacementTarget = target, Placement = PlacementMode.Bottom };
        AddShaderExplorerMenu(menu);
        menu.IsOpen = true;
    }

    private void AddShaderExplorerMenu(ContextMenu menu)
    {
        AddShaderExplorerActions(menu);
        if (HasPipeline(project))
        {
            AddExplorerAction(menu, T("Lucht en water…", "Sky and water…"), "TextureIcon", () =>
            {
                if (!ShaderEditing) OpenText(GuestShaders.Pipeline);
                if (shaderAssets is not { } ui) return;
                ui.Pictures.IsExpanded = true;
                ui.PictureTitle.BringIntoView();
            });
            AddExplorerAction(menu, T("GLSL-modules…", "GLSL modules…"), "CodeIcon", () =>
            {
                if (!ShaderEditing) OpenText(GuestShaders.Pipeline);
                if (shaderAssets is not { } ui) return;
                ui.Modules.IsExpanded = true;
                ui.ModuleTitle.BringIntoView();
            });
        }
        menu.Items.Add(new Separator());
        AddExplorerAction(menu, T("Volledig project", "Full project"), "FolderIcon", ToggleShaderExplorer);
    }
}
