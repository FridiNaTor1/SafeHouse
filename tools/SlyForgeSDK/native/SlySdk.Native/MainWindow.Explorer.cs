using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ExplorerAsset(string Path);
    private sealed record ExplorerResult(ExplorerEntry Header, string Location, TreeViewItem Node, int Line = 0);
    private readonly Dictionary<TreeViewItem, string> explorerFolders = [];
    private readonly Dictionary<string, bool> explorerExpansion = new(StringComparer.Ordinal);
    private readonly Dictionary<string, TreeViewItem> explorerAssetRows = new(StringComparer.Ordinal);
    private TreeViewItem? explorerAssets, explorerScene;
    private int explorerSession = -1;

    private void PrepareExplorer()
    {
        if (explorerSession == -1)
        {
            PreviewKeyDown += SearchProjectShortcut;
            InstallExplorerFooter();
        }
        if (explorerSession != projectSession)
        {
            explorerSession = projectSession;
            shaderShowProject = false;
            ClearExplorerProposal();
            explorerExpansion.Clear();
            explorerOutlines.Clear();
            explorerScope = ExplorerScope.Project;
            ExplorerSearch.Clear();
        }
        else
            foreach (var (node, id) in explorerFolders) explorerExpansion[id] = node.IsExpanded;
        explorerFolders.Clear();
        explorerAssetRows.Clear();
        explorerAssets = explorerScene = null;
        if (ShaderExplorerOnly && explorerScope is ExplorerScope.Worlds or ExplorerScope.Sdk)
            explorerScope = ExplorerScope.Project;
        ReadExplorerPins();
        scopeGroups.Clear();
        BuildExplorerScopes();
        Explain(ExplorerReset, T("Zoekopdracht wissen", "Clear search") + " · Esc");
        Explain(ExplorerAdd, ShaderExplorerOnly ? T("Shaderonderdelen", "Shader tools") : T("Bestand of object toevoegen", "Add file or object"));
        Explain(ExplorerLocate, T("Toon actief bestand of selectie", "Locate active file or selection"));
        Explain(ExplorerOverflow, T("Projectacties", "Project actions"));
        Explain(ExplorerCollapse, T("Projectmappen inklappen", "Collapse project folders"));
        AutomationProperties.SetName(ProjectTree, ExplorerTitle);
        AutomationProperties.SetName(ExplorerResults, T("Zoekresultaten", "Search results"));
        AutomationProperties.SetHelpText(ProjectTree,
            T("Pijltjes om te bladeren, Enter om te openen, spatie om vast te maken. Typ om te zoeken.",
              "Browse with arrows, Enter to open, Space to pin. Type to search."));

        static void Explain(FrameworkElement item, string title)
        {
            item.ToolTip = title;
            AutomationProperties.SetName(item, title);
        }
    }

    private void TrackFolder(TreeViewItem folder, string id, bool expanded)
    {
        explorerFolders.Add(folder, id);
        folder.IsExpanded = explorerExpansion.GetValueOrDefault(id, expanded);
    }

    private void AddExplorerFiles(TreeViewItem parent, IEnumerable<string> paths, bool sources)
    {
        // Compact single-child directories, keeping full paths for tooltips, commands and search.
        var files = paths.Distinct(StringComparer.Ordinal).Select(path =>
        {
            var engine = sources ? ModRuntimeSourceFor(path) : null;
            var relative = engine is not null ? $"SafeHouse/{engine.RelativePath}" : path;
            var baseFolder = sources ? "scripts/" : "assets/";
            if (relative.StartsWith(baseFolder, StringComparison.OrdinalIgnoreCase))
                relative = relative[baseFolder.Length..];
            var hint = engine is not null ? $"{ScriptFileOrigin(path)}\n{engine.RelativePath}" : path;
            return (Path: path, Parts: relative.Split('/'), Hint: hint);
        }).OrderBy(file => file.Path, StringComparer.OrdinalIgnoreCase).ToArray();
        AddChildren(parent, files, 0, 0);

        void AddChildren(TreeViewItem owner, (string Path, string[] Parts, string Hint)[] children, int depth, int level)
        {
            var directories = children.Where(f => f.Parts.Length > depth + 1)
                .GroupBy(f => level == 2 ? string.Join("/", f.Parts[depth..^1]) : f.Parts[depth])
                .OrderBy(dir => dir.Key, StringComparer.OrdinalIgnoreCase);
            foreach (var directory in directories)
            {
                var entries = directory.ToArray();
                var parts = entries[0].Parts;
                int next = level == 2 ? parts.Length - 1 : depth + 1;
                while (next < parts.Length - 1 &&
                    entries.All(file => file.Parts.Length > next + 1 && file.Parts[next] == parts[next]))
                    next++;
                var prefix = string.Join("/", parts[..next]);
                var folder = ExplorerNode(string.Join("/", parts[depth..next]), "FolderIcon", tooltip: prefix, color: "Warning");
                TrackFolder(folder, (sources ? "source/" : "media/") + prefix, level < 2 && files.Length <= 48);
                owner.Items.Add(folder);
                AddChildren(folder, entries, next, level + 1);
            }
            foreach (var (path, parts, hint) in children.Where(f => f.Parts.Length == depth + 1))
            {
                var ext = Path.GetExtension(path).ToLowerInvariant();
                var icon = ext switch
                {
                    ".glb" => "MeshIcon", ".png" => "TextureIcon", ".json" => "ObjectsIcon",
                    ".h" or ".hpp" => "BookIcon", ".cpp" or ".c" or ".lua" => "CodeIcon", _ => "DocumentIcon"
                };
                var row = ExplorerNode(parts[^1], icon, sources ? ScriptFileAction + path : null, hint,
                    ext switch { ".json" => "Warning", ".lua" or ".png" => "Good", ".hpp" or ".h" => "Muted", _ => "AccentHover" });
                if (!sources)
                {
                    row.Tag = new ExplorerAsset(path);
                    explorerAssetRows.Add(path, row);
                }
                DecorateExplorerFile(row);
                owner.Items.Add(row);
            }
        }
    }

    // Use the same portable paths for the explorer, browser and Model Builder.
    // Guest media can also live in standalone ABI 0.1 projects with no behavior.
    private static IEnumerable<string> ProjectAssetPaths(ProjectArchive archive, string extension)
    {
        bool guest = GuestWorkspace.IsGuest(archive);
        return archive.Entries.Keys.Where(path => path.EndsWith(extension, StringComparison.OrdinalIgnoreCase) &&
            (path.StartsWith("assets/", StringComparison.OrdinalIgnoreCase) || guest && GuestLibrary.AssetName(path)))
            .Concat(BehaviorAssets(archive, extension));
    }

    private IEnumerable<string> ExplorerMedia() => project is { } archive
        ? ProjectAssetPaths(archive, ".glb").Concat(ProjectAssetPaths(archive, ".png")) : [];

    private void SyncExplorerAssets()
    {
        if (explorerAssets is null || explorerScene is null || explorerSession != projectSession) return;
        var previous = updatingProjectTree;
        updatingProjectTree = true;
        try
        {
            // Imports and scene undo update the browser without rebuilding the live world hierarchy.
            var changed = false;
            var paths = ExplorerMedia().Distinct(StringComparer.Ordinal).ToArray();
            if (paths.Length != explorerAssetRows.Count || paths.Any(path => !explorerAssetRows.ContainsKey(path)))
            {
                foreach (var (node, key) in explorerFolders.Where(pair => pair.Value.StartsWith("media/", StringComparison.Ordinal)).ToArray())
                {
                    explorerExpansion[key] = node.IsExpanded;
                    explorerFolders.Remove(node);
                }
                explorerAssets.Items.Clear();
                explorerAssetRows.Clear();
                if (IsGuestProject) AddGuestExplorerMedia(explorerAssets, paths);
                else AddExplorerFiles(explorerAssets, paths, false);
                ExplorerGroupHeader(explorerAssets, paths.Length.ToString());
                explorerAssets.Visibility = paths.Length > 0 && InExplorerScope(explorerAssets)
                    ? Visibility.Visible : Visibility.Collapsed;
                changed = true;
            }
            if (!explorerScene.Items.OfType<TreeViewItem>().Select(row => row.Tag as SceneItem).SequenceEqual(scene))
            {
                explorerScene.Items.Clear();
                foreach (var item in scene)
                {
                    var row = ExplorerNode(item.Name, "MeshIcon", tooltip: $"{item.Name}\n{item.Asset}");
                    row.Tag = item;
                    explorerScene.Items.Add(row);
                }
                explorerScene.Header = ((ExplorerEntry)explorerScene.Header) with
                {
                    Detail = scene.Count == 0 ? "" : scene.Count.ToString()
                };
                changed = true;
            }
            if (changed && !previous) FilterExplorer();
        }
        finally { updatingProjectTree = previous; }
    }

    private BrowserItem PreviewExplorerAsset(string path)
    {
        if (project?.Entries.ContainsKey(path) != true) throw new FileNotFoundException(path);
        Show(path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) ? "assets" : "textures");
        AssetSource.SelectedIndex = 0;
        BrowserQuery.Clear();
        var tile = AssetTiles.Items.OfType<BrowserItem>().First(item => item.FromProject && item.Value == path);
        AssetTiles.SelectedItem = tile;
        AssetTiles.ScrollIntoView(tile);
        if (explorerAssetRows.TryGetValue(path, out var node)) RevealExplorerNode(node);
        return tile;
    }

    private void SelectExplorerSceneItem(SceneItem item)
    {
        if (!scene.Contains(item)) return;
        if (current != "scene") Show("scene");
        BrowserQuery.Clear();
        SetSelection(item);
        if (explorerScene?.Items.OfType<TreeViewItem>().FirstOrDefault(n => ReferenceEquals(n.Tag, item)) is { } node)
            RevealExplorerNode(node);
    }

    private void RevealExplorerNode(TreeViewItem node)
    {
        var old = updatingProjectTree;
        updatingProjectTree = true;
        try
        {
            if (!InExplorerScope(node) && explorerScope != ExplorerScope.Pinned)
            {
                explorerScope = ExplorerScope.Project;
                RefreshExplorerScope();
                FilterExplorer();
            }
            for (var owner = LogicalTreeHelper.GetParent(node) as TreeViewItem; owner is not null;
                 owner = LogicalTreeHelper.GetParent(owner) as TreeViewItem)
                owner.IsExpanded = true;
            node.IsSelected = true;
            UpdateExplorerFooter();
            Dispatcher.BeginInvoke(DispatcherPriority.Loaded, new Action(() =>
            {
                if (node.IsSelected && node.IsVisible) BringExplorerHeaderIntoView(node);
            }));
        }
        finally { updatingProjectTree = old; }
    }

    private void LocateExplorerItem(object sender, RoutedEventArgs e)
    {
        ChooseExplorerScope(ExplorerScope.Project);
        ExplorerSearch.Clear();
        if (InAssetLibrary && AssetTiles.SelectedItem is BrowserItem { FromProject: true } file
            && explorerAssetRows.TryGetValue(file.Value, out var asset))
            RevealExplorerNode(asset);
        else if (current == "scene" && selected is not null
                 && explorerScene?.Items.OfType<TreeViewItem>().FirstOrDefault(n => ReferenceEquals(n.Tag, selected)) is { } row)
            RevealExplorerNode(row);
        else
        {
            SelectWorkspaceInTree(current);
            if (ProjectTree.SelectedItem is TreeViewItem active) RevealExplorerNode(active);
        }
    }

    private void ToggleExplorerFolders(object sender, RoutedEventArgs e) => SetExplorerExpansion(false);

    private void SetExplorerExpansion(bool expand)
    {
        ExplorerSearch.Clear();
        if (ProjectTree.Items.Count == 0) return;
        var old = updatingProjectTree;
        updatingProjectTree = true;
        try
        {
            var root = (TreeViewItem)ProjectTree.Items[0];
            root.IsExpanded = true;
            foreach (var group in root.Items.OfType<TreeViewItem>().Where(item => item.HasItems))
                group.IsExpanded = expand;
            foreach (var node in explorerFolders.Keys) node.IsExpanded = expand;
            // Do not materialize thousands of lazy native objects or scripts on Expand.
            if (!expand && gameLevelsTree is not null) gameLevelsTree.IsExpanded = false;
        }
        finally { updatingProjectTree = old; }
    }

    private void AddExplorerItem(object sender, RoutedEventArgs e)
    {
        if (ShaderExplorerOnly) { ShowShaderExplorerMenu(ExplorerAdd); return; }
        var menu = project == null ? new ContextMenu() : ExplorerSourceMenu();
        if (project == null)
        {
            AddExplorerAction(menu, T("Nieuw project…", "New project…"), "NewIcon", () => Run("new"));
            AddExplorerAction(menu, T("Open project…", "Open project…"), "FolderIcon", () => Run("open"));
        }
        menu.Items.Add(new Separator());
        AddExplorerAction(menu, "Shader Studio", "LightIcon", () => Run("shader-studio"));
        AddExplorerAction(menu, T("Nieuwe wereld…", "New world…"), "WorldIcon", () => Run("level-design-new"), NewDesignMenu.IsEnabled);
        AddExplorerAction(menu, T("Project uit onderdelen…", "Project from components…"), "ObjectsIcon",
            () => Run("component-builder"), ComponentProjectMenu.IsEnabled);
        if (!IsGuestProject)
        {
            AddExplorerAction(menu, T("Nieuw model…", "New model…"), "MeshIcon", () => Run("builder"));
            AddExplorerAction(menu, T("Importeer GLB…", "Import GLB…"), "MeshIcon", ImportModel);
            AddExplorerAction(menu, T("Importeer PNG…", "Import PNG…"), "TextureIcon", () => { Show("textures"); ImportTexture(); });
        }

        menu.Placement = PlacementMode.Bottom;
        menu.PlacementTarget = ExplorerAdd;
        menu.IsOpen = true;
    }

    private void ExplorerSearchChanged(object sender, TextChangedEventArgs e)
    {
        if (ready && !updatingProjectTree) FilterExplorer();
    }

    private void FilterExplorer()
    {
        var query = ExplorerSearch.Text.Trim().Replace('\\', '/');
        bool pins = explorerScope == ExplorerScope.Pinned;
        bool symbols = query.StartsWith('@');
        bool active = query.Length > 0 || pins;
        if (symbols) query = query[1..].TrimStart();
        ExplorerReset.Visibility = ExplorerSearch.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        ExplorerSearchHint.Visibility = ExplorerSearch.Text.Length > 0 ? Visibility.Collapsed : Visibility.Visible;
        ProjectTree.Visibility = active ? Visibility.Collapsed : Visibility.Visible;
        ExplorerResults.Visibility = active ? Visibility.Visible : Visibility.Collapsed;
        ExplorerMatches.Visibility = active ? Visibility.Visible : Visibility.Collapsed;
        ExplorerResults.ItemsSource = null;
        UpdateExplorerFooter();
        if (!active) return;

        int line = 0;
        int split = query.LastIndexOf(':');
        if (!symbols && split > 0 &&
            int.TryParse(query.AsSpan(split + 1), out var number) && number > 0)
        {
            line = number;
            query = query[..split].TrimEnd();
        }
        var words = query.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        var levelTerms = LevelCatalog.Terms(query);
        var results = new List<ExplorerResult>();
        var indexedSources = new HashSet<string>(StringComparer.Ordinal);
        foreach (var root in ProjectTree.Items.OfType<TreeViewItem>()) Visit(root, "");
        ExplorerResults.ItemsSource = results.OrderByDescending(row =>
            row.Header.Label.Equals(query, StringComparison.OrdinalIgnoreCase) ? 3 :
            row.Header.Label.StartsWith(query, StringComparison.OrdinalIgnoreCase) ? 2 :
            words.All(word => row.Header.Label.Contains(word, StringComparison.OrdinalIgnoreCase)) ? 1 : 0).ToArray();
        ExplorerResults.SelectedIndex = results.Count == 0 ? -1 : 0;
        if (ExplorerResults.HasItems) ExplorerResults.ScrollIntoView(ExplorerResults.SelectedItem);
        ExplorerMatches.Text = results.Count == 0 && pins && query.Length == 0
            ? T("Rechtsklik op een bestand en kies Vastmaken.", "Right-click a file and choose Pin file.")
            : results.Count == 0 && explorerScope != ExplorerScope.Project
                ? T("Geen resultaat in dit filter. Kies Alles.", "No matches in this filter. Choose All.")
            : results.Count == 0 ? T("Geen resultaten. Esc wist je zoekopdracht.", "No matches. Esc clears the search.")
            : T($"{results.Count} gevonden · Enter opent", $"{results.Count} found · Enter to open");

        void Visit(TreeViewItem node, string parent)
        {
            if (node.Visibility == Visibility.Collapsed || node.Header is not ExplorerEntry header) return;
            if (node.Tag is string source && source.StartsWith(ScriptFileAction, StringComparison.Ordinal)
                && !indexedSources.Add(source)) return;
            var level = node.Tag is SafeHouseInstallations.World world ? explorerLevels.GetValueOrDefault(world) : null;
            var location = node.Tag switch
            {
                SafeHouseInstallations.World when level != null => level.Identity + " · " + level.Episode,
                ExplorerAsset media => media.Path,
                SceneItem item => item.Asset,
                string path when path.StartsWith(ScriptFileAction, StringComparison.Ordinal) => path[ScriptFileAction.Length..],
                _ => parent
            };
            var search = $"{header.Label} {location} {node.ToolTip as string} {header.Detail}";
            if (ShaderExplorerOnly) search += " " + parent;
            if (!pins || header.Pinned)
            {
                if (symbols) AppendExplorerSymbols(node, words, results);
                else if (node.Tag is not null && InExplorerScope(node) &&
                    (line == 0 || node.Tag is string file && file.StartsWith(ScriptFileAction, StringComparison.Ordinal)) &&
                    (level != null ? level.Matches(levelTerms) :
                        words.All(word => search.Contains(word, StringComparison.OrdinalIgnoreCase))))
                    results.Add(new ExplorerResult(header, line > 0 ? $"{location} · {line}" : location, node, line));
            }
            if (node == liveSceneBranch || node == activeLevelScripts) return;
            var folder = parent.Length == 0 ? header.Label : $"{parent} / {header.Label}";
            foreach (var child in node.Items.OfType<TreeViewItem>()) Visit(child, folder);
        }
    }

    private void ResetExplorerFilter(object sender, RoutedEventArgs e)
    {
        ExplorerSearch.Clear();
        ExplorerSearch.Focus();
    }

    private void SearchProjectShortcut(object sender, KeyEventArgs e)
    {
        if (Keyboard.Modifiers != ModifierKeys.Control || e.Key != Key.OemSemicolon || !ExplorerSearch.IsVisible) return;
        e.Handled = true;
        ExplorerSearch.Focus();
        ExplorerSearch.SelectAll();
    }

    private void ExplorerKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            ExplorerSearch.Clear();
            if (explorerScope == ExplorerScope.Pinned) ChooseExplorerScope(ExplorerScope.Project);
            FocusExplorerSelection();
        }
        else if (sender == ExplorerResults && e.Key == Key.Space && ExplorerResults.SelectedItem is ExplorerResult row &&
                 ExplorerFile(row.Node) is { } path)
        {
            if (!e.IsRepeat) ToggleExplorerPin(path);
        }
        else if (e.Key == Key.Enter && ExplorerResults.SelectedItem is ExplorerResult selected)
            OpenExplorerResult(selected);
        else if (e.Key is Key.Down or Key.Up && ExplorerResults.HasItems)
        {
            ExplorerResults.SelectedIndex = Math.Clamp(ExplorerResults.SelectedIndex + (e.Key == Key.Down ? 1 : -1),
                0, ExplorerResults.Items.Count - 1);
            ExplorerResults.ScrollIntoView(ExplorerResults.SelectedItem);
        }
        else if (e.Key == Key.Down && ProjectTree.IsVisible) FocusExplorerSelection();
        else return;
        e.Handled = true;
    }

    private void ExplorerMouseUp(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject source &&
            ItemsControl.ContainerFromElement(ExplorerResults, source) is ListBoxItem { DataContext: ExplorerResult result })
            OpenExplorerResult(result);
    }

    private void OpenExplorerResult(ExplorerResult result)
    {
        if (explorerScope == ExplorerScope.Pinned) ChooseExplorerScope(ExplorerScope.Project);
        ExplorerSearch.Clear();
        var node = result.Node;
        RevealExplorerNode(node);
        NavigateExplorer(node);
        if (result.Line > 0 && node.Tag as string == ScriptFileAction + sourcePath && current == "scripts")
            EditorJump(Math.Clamp(result.Line, 1, CodeEditor.Document.LineCount));
    }
}
