using System.IO;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static string? ExplorerFile(TreeViewItem? node) => node?.Tag switch
    {
        ExplorerAsset asset => asset.Path,
        string source when source.StartsWith(ScriptFileAction,StringComparison.Ordinal) => source[ScriptFileAction.Length..],
        _ => null
    };

    private string? PinProject => projectPath is { Length: >0 } path
        ? GuestWorkspace.Hash(System.Text.Encoding.UTF8.GetBytes(Path.GetFullPath(path).ToUpperInvariant())) : null;
    private HashSet<string> explorerPinned = new(StringComparer.Ordinal);
    private readonly Button explorerContext = new();

    private void ReadExplorerPins()
    {
        settings.ExplorerPins ??= new();
        explorerPinned = new(PinProject is { } key && settings.ExplorerPins.GetValueOrDefault(key) is { } saved
            ? saved : Array.Empty<string>(), StringComparer.Ordinal);
    }

    private void DecorateExplorerFile(TreeViewItem row,string detail="")
    {
        if (row.Header is ExplorerEntry header && ExplorerFile(row) is { } path)
        {
            if (project?.Entries.TryGetValue(path, out var data) == true)
            {
                string size = data.Length switch
                {
                    >= 1024 * 1024 => $"{data.Length / 1048576d:0.#} MiB",
                    >= 1024 => $"{data.Length / 1024d:0.#} KiB",
                    _ => $"{data.Length} B"
                };
                if (detail == "" && row.Tag is ExplorerAsset) detail = size;
                row.ToolTip = $"{row.ToolTip}\n{size}";
            }
            row.Header=header with { Pinned=explorerPinned.Contains(path), Detail=detail };
            row.Padding=new Thickness(4,3,3,3);
        }
    }

    private void ToggleSelectedPin(object sender,RoutedEventArgs e)
    {
        if (ExplorerFile(ProjectTree.SelectedItem as TreeViewItem) is { } file) ToggleExplorerPin(file);
    }

    private void ToggleExplorerPin(string file)
    {
        if (!explorerPinned.Remove(file)) explorerPinned.Add(file);
        if (PinProject is { } key)
        {
            if (explorerPinned.Count==0) settings.ExplorerPins.Remove(key);
            else settings.ExplorerPins[key]=explorerPinned.Order(StringComparer.Ordinal).ToArray();
            WriteSettings();
        }
        foreach(var root in ProjectTree.Items.OfType<TreeViewItem>()) Visit(root);
        FilterExplorer();
        UpdateExplorerFooter();
        void Visit(TreeViewItem node)
        {
            if (node==liveSceneBranch || node==activeLevelScripts) return;
            if (ExplorerFile(node)==file && node.Header is ExplorerEntry header)
                node.Header=header with { Pinned=explorerPinned.Contains(file) };
            foreach (var child in node.Items.OfType<TreeViewItem>()) Visit(child);
        }
    }

    private string PinText(string path) => explorerPinned.Contains(path)
        ? T("Losmaken","Unpin file") : T("Vastmaken","Pin file");

    private string? CompanionPath(string file)
    {
        if (!IsGuestProject || project==null || !GuestWorkspace.Source(file)) return null;
        var name=Path.GetFileNameWithoutExtension(file);
        var candidates=Path.GetExtension(file) is ".cpp" or ".c"
            ? new [] { $"include/{name}.hpp", $"include/{name}.h" }
            : new [] { $"src/{name}.cpp", $"src/{name}.c" };
        return candidates.FirstOrDefault(project.Entries.ContainsKey);
    }

    private void InstallExplorerFooter()
    {
        explorerContext.Style = (Style)FindResource("ExplorerTool");
        explorerContext.Content = new System.Windows.Shapes.Path
        {
            Style = (Style)FindResource("Glyph"), Data = (Geometry)FindResource("ExplorerDotsIcon"),
            StrokeThickness = 3, Width = 16, Height = 5
        };
        DockPanel.SetDock(explorerContext, Dock.Right);
        ((DockPanel)ExplorerFooter.Child).Children.Insert(0, explorerContext);
        explorerContext.Click += (_, _) => Try(() =>
        {
            if (ProjectTree.SelectedItem is not TreeViewItem node || !node.IsVisible) return;
            var menu = node.ContextMenu ?? new ContextMenu();
            if (node.ContextMenu == null)
            {
                if (ExplorerFile(node) is { } path) AddExplorerFileActions(menu, path, node.Tag is string);
                else AddExplorerActions(menu, node);
            }
            if (!menu.HasItems) return;
            var target = menu.PlacementTarget;
            var placement = menu.Placement;
            menu.PlacementTarget = explorerContext;
            menu.Placement = PlacementMode.Top;
            menu.Closed += RestorePlacement;
            menu.IsOpen = true;
            void RestorePlacement(object sender, RoutedEventArgs e)
            {
                menu.Closed -= RestorePlacement;
                menu.PlacementTarget = target;
                menu.Placement = placement;
            }
        });
    }

    private void UpdateExplorerFooter()
    {
        ExplorerFooter.Visibility=Visibility.Collapsed;
        if (ProjectTree.SelectedItem is not TreeViewItem node || !InExplorerScope(node) ||
            ExplorerResults.Visibility == Visibility.Visible || IsLiveExplorerNode(node)) return;
        explorerContext.ToolTip = T("Acties voor selectie", "Selection actions") + " · Shift+F10";
        AutomationProperties.SetName(explorerContext, (string)explorerContext.ToolTip);
        if (ExplorerFile(node) is not { } path)
        {
            if (node.Header is not ExplorerEntry header) return;
            ExplorerPin.Visibility = ExplorerCompanion.Visibility = Visibility.Collapsed;
            ExplorerSelectionPath.Text = node.Tag switch
            {
                "overview" when project != null => $"{project.Author} · v{project.Version}",
                SafeHouseInstallations.World world => $"{world.Record:D2} · {world.Code}",
                SceneItem instance => instance.Asset,
                _ when node.HasItems => header.Label + " · " + node.Items.Count,
                _ => header.Label
            };
            ExplorerSelectionPath.ToolTip = node.ToolTip ?? header.Label;
            ExplorerFooter.Visibility = Visibility.Visible;
            return;
        }
        ExplorerFooter.Visibility=Visibility.Visible;
        ExplorerPin.Visibility=Visibility.Visible;
        var pinned=explorerPinned.Contains(path);
        string label=path.StartsWith("files/",StringComparison.Ordinal) ? Path.GetFileName(path) :
            path.StartsWith(SdkHeaders.Prefix, StringComparison.Ordinal) ? path[SdkHeaders.Prefix.Length..] : path;
        ExplorerSelectionPath.Text=path==project?.Cover ? T("Modafbeelding","Mod cover") : label;
        ExplorerSelectionPath.ToolTip=path;
        ExplorerPin.ToolTip=PinText(path) + T(" · Spatie", " · Space");
        AutomationProperties.SetName(ExplorerPin, PinText(path));
        ExplorerPinGlyph.Stroke=(Brush)FindResource(pinned ? "Warning" : "Muted");
        var pair=CompanionPath(path);
        ExplorerCompanion.Visibility=pair!=null ? Visibility.Visible : Visibility.Collapsed;
        if (pair!=null)
        {
            var title=T("Open ","Open ")+pair;
            ExplorerCompanion.ToolTip=title;
            AutomationProperties.SetName(ExplorerCompanion,title);
        }
    }

    private void OpenExplorerCompanion(object sender,RoutedEventArgs e)
    {
        if (ExplorerFile(ProjectTree.SelectedItem as TreeViewItem) is { } path && CompanionPath(path) is { } other)
            Try(()=>OpenText(other));
    }

    private void ExplorerTreeKeys(object sender,KeyEventArgs e)
    {
        if (sender != ProjectTree || Keyboard.Modifiers.HasFlag(ModifierKeys.Alt)) return;
        if (ProjectTree.SelectedItem is not TreeViewItem node || !node.IsVisible)
        {
            if (e.Key is Key.Down or Key.Up or Key.Home)
            {
                FocusExplorerSelection();
                e.Handled = true;
            }
            return;
        }
        if (IsLiveExplorerNode(node)) return;
        if (Keyboard.Modifiers == ModifierKeys.None && MoveExplorerSelection(node, e.Key))
        {
            e.Handled = true;
            return;
        }
        if (Keyboard.Modifiers==ModifierKeys.None && e.Key==Key.Enter)
        {
            e.Handled=true;
            if (e.IsRepeat) return;
            if(node.Tag==null) node.IsExpanded=!node.IsExpanded;
            else NavigateExplorer(node);
        }
        else if(Keyboard.Modifiers==ModifierKeys.Control && e.Key==Key.C && ExplorerFile(node) is { } path)
        {
            e.Handled=true;
            Try(()=>Clipboard.SetText(path));
        }
        else if (Keyboard.Modifiers == ModifierKeys.None && e.Key == Key.Space && ExplorerFile(node) is { } pin)
        {
            e.Handled = true;
            if (!e.IsRepeat) ToggleExplorerPin(pin);
        }
    }

    private void OpenExplorerTools(object sender,RoutedEventArgs e)
    {
        if (ShaderExplorerOnly) { ShowShaderExplorerMenu(ExplorerOverflow); return; }
        var menu=new ContextMenu { PlacementTarget=ExplorerOverflow,Placement=PlacementMode.Bottom };
        AddExplorerAction(menu, ShortcutTip("Alle gereedschappen…   Ctrl+K", "All tools…   Ctrl+K"), "SearchIcon", FindWorkspaceCommand);
        AddExplorerAction(menu,"Shader Studio", "LightIcon", () => Run("shader-studio"));
        AddExplorerAction(menu,"Blender / VFX", "MeshIcon", () => Run("blender-studio"));
        AddExplorerAction(menu,T("Startprojecten…","Starter projects…"),"ObjectsIcon",()=>OpenExplorerPalette(PaletteArea.Starters));
        menu.Items.Add(new Separator());
        if (project!=null)
        {
            AddExplorerAction(menu,T("Projectoverzicht","Project overview"),"OverviewIcon",()=>Run("overview"));
            if (IsGuestProject)
            {
                AddExplorerAction(menu,T("Bouw mod","Build mod"),"BuildIcon",()=>Run("buildGuest"),BuildGuestMenu.IsEnabled);
                AddExplorerAction(menu,T("Inspecteer WASM…","Inspect WASM…"),"CodeIcon",()=>Run("inspect-wasm"),BuildGuestMenu.IsEnabled);
                AddExplorerAction(menu,T("Rechten en mods…","Permissions and mods…"),"ExplorerShieldIcon",EditGuestDependencies);
            }
            if (projectPath is { } file && Path.GetDirectoryName(file) is { } folder && Directory.Exists(folder))
                AddExplorerAction(menu,T("Open projectmap","Open project folder"),"FolderIcon",()=>
                    System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(folder){UseShellExecute=true})?.Dispose());
            menu.Items.Add(new Separator());
        }
        AddExplorerAction(menu,T("Zoek symbool…","Find symbol…"),"SearchIcon",()=>{
            ChooseExplorerScope(ExplorerScope.Code);
            ExplorerSearch.Text="@";
            ExplorerSearch.Focus();
            ExplorerSearch.CaretIndex=1;
        });
        AddExplorerAction(menu,"Game API…","BookIcon",()=>Run("explorer-api"));
        AddExplorerAction(menu,T("Spelvoorbeelden…","Game samples…"),"ExplorerLayerIcon",()=>Run("game-samples"));
        menu.Items.Add(new Separator());
        AddExplorerAction(menu,T("Alles uitklappen","Expand all"),"ExplorerLayerIcon",()=>SetExplorerExpansion(true));
        AddExplorerAction(menu,T("Alles inklappen","Collapse all"),"ExplorerFoldIcon",()=>SetExplorerExpansion(false));
        menu.IsOpen=true;
    }

    private void OpenExplorerResultsMenu(object sender,ContextMenuEventArgs e)
    {
        var row = e.OriginalSource is DependencyObject source &&
            ItemsControl.ContainerFromElement(ExplorerResults,source) is ListBoxItem { DataContext: ExplorerResult found }
            ? found : e.CursorLeft<0 && e.CursorTop<0 ? ExplorerResults.SelectedItem as ExplorerResult : null;
        var menu=ExplorerResults.ContextMenu;
        menu.Items.Clear();
        if (row==null){e.Handled=true;return;}
        if (row.Line>0 || ExplorerFile(row.Node)==null)
            AddExplorerAction(menu,T("Openen","Open"),"DocumentIcon",()=>OpenExplorerResult(row));
        if (ExplorerFile(row.Node) is { } path)
            AddExplorerFileActions(menu,path,row.Node.Tag is string);
        else if(row.Node.Tag is SafeHouseInstallations.World world) AddWorldExplorerActions(menu,world);
    }

    private string? ExplorerInclude(string path)
    {
        if (!IsGuestProject || project==null) return null;
        if (SdkHeaders.Is(path))
        {
            var relative=path[SdkHeaders.Prefix.Length..];
            return relative.StartsWith("sly/detail/",StringComparison.Ordinal) ? null : "#include <"+relative+">";
        }
        return path.StartsWith("include/",StringComparison.Ordinal) && GuestWorkspace.Source(path) &&
            project.Entries.ContainsKey(path) ? "#include \""+Path.GetFileName(path)+"\"" : null;
    }

    private string? IncludeTarget()
    {
        if (!IsGuestProject || project==null) return null;
        if (current=="scripts" && sourcePath is { } path && GuestWorkspace.Source(path) && Path.GetExtension(path) is ".cpp" or ".c")
            return path;
        return GuestWorkspace.EntrySource(project.Entries.Keys);
    }

    private LibraryEdit? PlanExplorerInclude(string header,string target)
    {
        if (project==null || ExplorerInclude(header) is not { } directive || !GuestWorkspace.Source(target) ||
            !project.Entries.ContainsKey(target) || (target.EndsWith(".c",StringComparison.Ordinal) &&
            (!header.EndsWith(".h",StringComparison.Ordinal) || SdkHeaders.Is(header) && header!=SdkHeaders.Prefix+"sly/sdk.h"))) return null;
        string text=scriptDocuments.TryGetValue(target,out var doc) ? doc.Source.Text : project.ReadText(target);
        var key=Regex.Escape(directive[10..^1]);
        var code=new CppBrackets(text);
        foreach (Match m in Regex.Matches(text,@"(?m)^[ \t]*#[ \t]*include[ \t]*[""<](?:\./)?"+key+@"["">]",RegexOptions.IgnoreCase))
            if (code.InCode(m.Index)) return null;
        int offset=0;
        // Never insert after a preprocessor condition or inside a comment.
        foreach (Match m in Regex.Matches(text, """\G(?:[ \t]*(?:#\s*include[ \t]*(?:"[^"\r\n]+"|<[^>\r\n]+>)[ \t]*)?(?://[^\r\n]*)?\r?\n)"""))
            offset=m.Index+m.Length;
        return new(target,text,offset);
    }

    private bool InsertExplorerInclude(string header,string target)
    {
        if (ExplorerInclude(header) is not { } include || PlanExplorerInclude(header,target) is not { } plan) return false;
        OpenText(target);
        if (sourcePath!=target || CodeEditor.IsReadOnly || CodeEditor.Text!=plan.Source) return false;
        var line=include+(plan.Source.Contains("\r\n",StringComparison.Ordinal) ? "\r\n" : "\n");
        using (CodeEditor.Document.RunUpdate()) CodeEditor.Document.Insert(plan.Offset,line);
        JumpToGuestPosition(plan.Offset+line.Length);
        return true;
    }

    private void AddExplorerShortcuts(ContextMenu menu,string path,bool source)
    {
        AddExplorerAction(menu,PinText(path),"ExplorerPinIcon",()=>ToggleExplorerPin(path));
        if (menu.Items[^1] is MenuItem pin) pin.InputGestureText = T("Spatie", "Space");
        if (!source || !IsGuestProject) return;
        if (GuestWorkspace.Source(path) || SdkHeaders.Is(path) || path.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
            AddExplorerAction(menu,T("Zoek symbool in dit bestand…","Find symbol in this file…"),"SearchIcon",() => {
                ChooseExplorerScope(SdkHeaders.Is(path) ? ExplorerScope.Sdk : ExplorerScope.Code);
                ExplorerSearch.Text = "@" + path + " ";
                ExplorerSearch.Focus();
                ExplorerSearch.CaretIndex = ExplorerSearch.Text.Length;
            });
        if (CompanionPath(path) is { } other)
            AddExplorerAction(menu,T("Open ","Open ")+other,"ExplorerPairIcon",()=>OpenText(other));
        if (ExplorerInclude(path) is not { } include) return;
        AddExplorerAction(menu,T("Kopieer #include","Copy #include"),"CopyIcon",()=>Clipboard.SetText(include));
        if (IncludeTarget() is { } target && PlanExplorerInclude(path,target)!=null)
            AddExplorerAction(menu,T("Voeg toe aan ","Include in ")+Path.GetFileName(target),"AddIcon",()=>InsertExplorerInclude(path,target));
    }
}
