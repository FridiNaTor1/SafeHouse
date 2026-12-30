using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using PathGlyph = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class MainWindow
{
    private enum ExplorerScope { Project, Code, Assets, Worlds, Sdk, Pinned }
    private readonly Dictionary<TreeViewItem, ExplorerScope> scopeGroups = [];
    private ExplorerScope explorerScope;
    private readonly Dictionary<ExplorerScope, Button> scopeButtons = [];
    private readonly UniformGrid explorerQuickActions = new() { Rows = 1, Margin = new Thickness(3, 0, 3, 3) };
    private readonly Button explorerStarters = new(), explorerBlender = new();

    private void BuildExplorerScopes()
    {
        ProjectExplorerHeading.Text = T("Projectverkenner", "Project Explorer");
        if (scopeButtons.Count == 0)
        {
            foreach (var scope in Enum.GetValues<ExplorerScope>())
            {
                string icon = scope switch
                {
                    ExplorerScope.Code => "CodeIcon", ExplorerScope.Sdk => "BookIcon",
                    ExplorerScope.Assets => "MeshIcon", ExplorerScope.Worlds => "WorldIcon",
                    ExplorerScope.Pinned => "ExplorerPinIcon", _ => "FolderIcon"
                };
                var button = new Button
                {
                    Style = (Style)FindResource("ExplorerTool"), Margin = new Thickness(1,0,1,0),
                    Content = new PathGlyph { Style=(Style)FindResource("Glyph"), Data=(Geometry)FindResource(icon),
                        Width=14, Height=14 }
                };
                button.Click += (_,_) => ChooseExplorerScope(scope);
                scopeButtons.Add(scope, button);
                ExplorerScopes.Children.Add(button);
            }
            ExplorerHeadingIcon.SizeChanged += (_,_) => FitExplorerTitle();
            ProjectExplorerHeading.SizeChanged += (_,_) => FitExplorerTitle();
            ExplorerSearch.SizeChanged += (_,_) => FitExplorerSearchHint();
            ProjectTree.PreviewMouseLeftButtonDown += ClickExplorerFolder;
            DockPanel.SetDock(explorerQuickActions, Dock.Bottom);
            var dock = (DockPanel)ProjectExplorerDock.Child;
            dock.Children.Insert(dock.Children.IndexOf(ExplorerReview), explorerQuickActions);
            foreach (var button in new[] { explorerStarters, explorerBlender })
            {
                button.Margin = new Thickness(2, 3, 2, 1);
                button.Padding = new Thickness(2, 4, 2, 4);
                explorerQuickActions.Children.Add(button);
            }
            explorerStarters.Click += (_, _) => Try(() => OpenExplorerPalette(PaletteArea.Starters));
            explorerBlender.Click += (_, _) => Try(() => OpenBlenderStudio_Click(this, new RoutedEventArgs()));
            explorerQuickActions.SizeChanged += (_, _) => FitExplorerQuickActions();
        }
        FitExplorerQuickActions();
        explorerStarters.ToolTip = T("Startprojecten en onderdelen", "Starter projects and components");
        explorerBlender.ToolTip = T("Jetpack bewerken in Blender en VFX", "Edit a jetpack in Blender and VFX");
        foreach (var button in new[] { explorerStarters, explorerBlender })
            AutomationProperties.SetName(button, (string)button.ToolTip);
        foreach (var (scope, button) in scopeButtons)
        {
            var name = ScopeName(scope);
            button.ToolTip = name;
            AutomationProperties.SetName(button,name);
        }
        UpdateScopeButtons();
        RefreshExplorerPermissions();
    }

    private void FitExplorerQuickActions()
    {
        bool wide = explorerQuickActions.ActualWidth >= 16 * FontSize;
        explorerStarters.Content = wide ? T("Startprojecten", "Starter projects") : T("Maken", "Starters");
        explorerBlender.Content = wide ? "Blender / VFX" : "Blender";
    }

    private void RefreshExplorerPermissions()
    {
        if (permissionProposal is not { } proposal || proposal.Session != projectSession ||
            proposal.Revision != guestRevision || !IsGuestProject || modified || diskConflict)
        {
            ExplorerReview.Visibility = Visibility.Collapsed;
            return;
        }
        var codes = proposal.Hints.Codes;
        var title = T($"Rechten bekijken ({codes.Length})", $"Review permissions ({codes.Length})");
        ExplorerReviewLabel.Text = title;
        ExplorerReview.ToolTip = string.Join("\n", codes);
        AutomationProperties.SetName(ExplorerReview, title);
        ExplorerReview.Visibility = Visibility.Visible;
    }

    private void ReviewExplorerPermissions(object sender, RoutedEventArgs e)
    {
        if (permissionProposal is not { } proposal || !PermissionProposalCurrent(proposal))
        {
            ClearExplorerProposal();
            LogBuild(T("Het project is gewijzigd. Bouw opnieuw om de rechten te controleren.",
                "The project changed. Build again to check permissions."), OutputLevel.Warning);
            return;
        }
        Try(EditGuestDependencies);
    }

    private void ClearExplorerProposal()
    {
        if (permissionProposal == null) return;
        permissionProposal = null;
        ExplorerReview.Visibility = Visibility.Collapsed;
    }

    private void FitExplorerTitle()
    {
        // Keep the entire caption readable when the splitter is dragged to its minimum.
        var text = ProjectExplorerHeading;
        var width = new FormattedText(T("Projectverkenner","Project Explorer"),
            System.Globalization.CultureInfo.CurrentUICulture, FlowDirection.LeftToRight,
            new Typeface(text.FontFamily,text.FontStyle,text.FontWeight,text.FontStretch),text.FontSize,
            text.Foreground,VisualTreeHelper.GetDpi(text).PixelsPerDip).Width;
        var title = text.ActualWidth >= width + 1 ? T("Projectverkenner","Project Explorer") : "Project";
        if (text.Text != title) text.Text = title;
    }

    private string ScopeName(ExplorerScope scope) => scope switch
    {
        ExplorerScope.Code => T("Code en instellingen","Code and configuration"),
        ExplorerScope.Assets => T("Modellen en texturen","Models and textures"),
        ExplorerScope.Worlds => T("Scène en levels","Scene and levels"),
        ExplorerScope.Sdk => T("SDK en documentatie","SDK and documentation"),
        ExplorerScope.Pinned => T("Vastgemaakte bestanden","Pinned files"),
        _ => T("Volledig project","Entire project")
    };

    private void UpdateScopeButtons()
    {
        foreach (var (scope,button) in scopeButtons)
        {
            bool active = scope == explorerScope;
            button.Background = active ? (Brush)FindResource("Selected") : Brushes.Transparent;
            button.BorderBrush = active ? (Brush)FindResource("Accent") : Brushes.Transparent;
            ((PathGlyph)button.Content).Stroke = (Brush)FindResource(active ? "Text" : "Muted");
            AutomationProperties.SetItemStatus(button, active ? T("Actief","Active") : "");
        }
        FitExplorerSearchHint();
        var hint = ScopeName(explorerScope) + " · Ctrl+;\n" +
            T("Zoek op naam of pad. Gebruik @ voor functies en types.", "Search by name or path. Use @ for functions and types.");
        ExplorerSearch.ToolTip = hint;
        AutomationProperties.SetName(ExplorerSearch, hint);
    }

    private void FitExplorerSearchHint()
    {
        bool compact = ExplorerSearch.ActualWidth < 11.2 * ExplorerSearch.FontSize;
        ExplorerSearchHint.Text = compact ? T("Zoek","Search") : explorerScope switch
        {
            ExplorerScope.Code => T("Code of @symbool","Code or @symbol"),
            ExplorerScope.Assets => T("Zoek assets","Search assets"),
            ExplorerScope.Worlds => T("Zoek levels","Search levels"),
            ExplorerScope.Sdk => T("Zoek in SDK","Search SDK"),
            ExplorerScope.Pinned => T("Vastgemaakt","Pinned files"),
            _ => T("Zoek of @symbool","Search or @symbol")
        };
    }

    private void RefreshExplorerScope()
    {
        UpdateScopeButtons();
        if (ProjectTree.Items.Count == 0 || ProjectTree.Items[0] is not TreeViewItem root) return;
        foreach (var row in root.Items.OfType<TreeViewItem>())
        {
            bool show = explorerScope is ExplorerScope.Project or ExplorerScope.Pinned ||
                (scopeGroups.TryGetValue(row, out var area) && area == explorerScope) ||
                (IsJetpackProject && row == jetpackOtherTools);
            row.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        }
        if (IsJetpackProject)
            foreach (var (row,area) in scopeGroups)
                row.Visibility = explorerScope is ExplorerScope.Project or ExplorerScope.Pinned ||
                    area == explorerScope ? Visibility.Visible : Visibility.Collapsed;
    }

    private void ChooseExplorerScope(ExplorerScope scope)
    {
        bool previous = updatingProjectTree;
        updatingProjectTree = true;
        try
        {
            explorerScope = scope;
            RefreshExplorerScope();
            if (ProjectTree.Items.Count > 0 && ProjectTree.Items[0] is TreeViewItem root)
            {
                root.IsExpanded = true;
                if (scope is not (ExplorerScope.Project or ExplorerScope.Pinned))
                {
                    if (IsJetpackProject && jetpackOtherTools != null) jetpackOtherTools.IsExpanded = true;
                    foreach (var (row,area) in scopeGroups)
                        if (area==scope) row.IsExpanded=true;
                    if (scope==ExplorerScope.Worlds && gameLevelsTree!=null) gameLevelsTree.IsExpanded=true;
                }
            }
        }
        finally { updatingProjectTree = previous; }
        FilterExplorer();
        UpdateExplorerFooter();
    }

    private bool InExplorerScope(TreeViewItem node)
    {
        if (explorerScope is ExplorerScope.Project or ExplorerScope.Pinned) return true;
        for (TreeViewItem? item = node; item != null; item = LogicalTreeHelper.GetParent(item) as TreeViewItem)
            if (scopeGroups.TryGetValue(item, out var area)) return area == explorerScope;
        return false;
    }

    private void ClickExplorerFolder(object sender, MouseButtonEventArgs e)
    {
        if(e.ClickCount!=1 || e.OriginalSource is not DependencyObject source ||
            FindExplorerNode(source) is not { Tag:null, HasItems:true, Header: ExplorerEntry } folder ||
            !explorerFolders.ContainsKey(folder)) return;
        for (DependencyObject? p=source; p is not null && p!=folder; p=VisualTreeHelper.GetParent(p))
            if (p is ButtonBase || p is not Visual) return;
        folder.IsExpanded = !folder.IsExpanded;
        e.Handled = true;
    }

    private void ExplorerGroupHeader(TreeViewItem row,string detail="")
    {
        row.Header = ((ExplorerEntry)row.Header) with { Weight=FontWeights.SemiBold, Detail=detail };
        row.Padding = new Thickness(3,3,2,3);
    }

    private void AddGuestExplorerFiles(TreeViewItem code,TreeViewItem config,string[] paths)
    {
        string? entry = paths.Contains(GuestShaders.Fragment) ? GuestShaders.Fragment : GuestWorkspace.EntrySource(paths);
        var files = paths.Where(GuestWorkspace.Source).OrderBy(p=>p!=entry)
            .ThenBy(p=>!p.StartsWith("src/",StringComparison.Ordinal)).ThenBy(p=>p,StringComparer.OrdinalIgnoreCase).ToArray();
        ExplorerGroupHeader(code, files.Length.ToString());
        if (files.Length > 6)
        {
            foreach (string part in new[]{"src","include"})
            {
                var inFolder=files.Where(p=>p.StartsWith(part+"/",StringComparison.Ordinal)).ToArray();
                if (inFolder.Length==0) continue;
                var folder=ExplorerNode(part, "FolderIcon", color:"Warning");
                TrackFolder(folder,"source/"+part,true);
                ExplorerGroupHeader(folder,inFolder.Length.ToString());
                code.Items.Add(folder);
                foreach(var path in inFolder) folder.Items.Add(FileRow(path,false));
            }
        }
        else foreach(var path in files) code.Items.Add(FileRow(path,true));
        foreach (var path in paths.Where(p=>!GuestWorkspace.Source(p)).OrderBy(p=>p!=GuestWorkspace.Manifest))
            config.Items.Add(FileRow(path,false));
        if (HasPatrols)
            code.Items.Insert(0, ExplorerNode(PatrolAction, "WorldIcon", "patrol-routes",
                T("Bewerk de routes van patrouilleschepen op de wereldkaart.", "Edit patrol ship routes on the world map."), "AccentHover"));
        if (HasWorldMap)
            code.Items.Insert(0, ExplorerNode(WorldMapAction, "WorldIcon", "world-map",
                T("Verplaats eilanden en havens in de wereldkaart van dit project.", "Move islands and ports on this project's world map."), "AccentHover"));
        if (HasVehicleHud || HasHudDesign)
            code.Items.Insert(0, ExplorerNode(HudDesignerAction, "OverviewIcon", "hud-designer",
                HasVehicleHud ? T("Bewerk de meters, meldingen en garage van dit voertuig.", "Edit this vehicle's gauges, messages and garage.")
                    : T("Open het HUD-ontwerp in dit project.", "Open this project's HUD layout."), "AccentHover"));
        config.Items.Add(ExplorerNode(T("Rechten en mods…","Permissions and mods…"),"ExplorerShieldIcon","guestDependencies",
            T("Kies API-rechten en vereiste mods in manifest.json.","Choose permissions and required mods in manifest.json."),"AccentHover"));

        TreeViewItem FileRow(string path,bool detail)
        {
            var ext=Path.GetExtension(path).ToLowerInvariant();
            var (icon,color)=ext switch {
                ".json" => ("ExplorerConfigIcon","Warning"),
                ".h" or ".hpp" => ("ExplorerHeaderIcon","AccentHover"),
                _ => ("CodeIcon","ExplorerCodeBrush")
            };
            var row=ExplorerNode(Path.GetFileName(path),icon,ScriptFileAction+path,path,color);
            DecorateExplorerFile(row,detail ? path.Split('/')[0] : "");
            return row;
        }
    }

    private void AddGuestExplorerMedia(TreeViewItem parent,string[] paths)
    {
        ExplorerGroupHeader(parent,paths.Length.ToString());
        if (paths.Length==0)
            parent.Items.Add(ExplorerNode(T("Modellen bekijken","Browse models"),"MeshIcon","assets"));
        var conflicts=paths.GroupBy(path=>Path.GetFileName(path),StringComparer.OrdinalIgnoreCase)
            .Where(g=>g.Count()>1).Select(g=>g.Key).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var path in paths.OrderBy(p=>p==project?.Cover).ThenBy(p=>p,StringComparer.OrdinalIgnoreCase))
        {
            bool cover=path==project?.Cover;
            bool model=path.EndsWith(".glb",StringComparison.OrdinalIgnoreCase);
            string label=cover ? T("Modafbeelding","Mod cover") : Path.GetFileName(path);
            if(!cover && conflicts.Contains(label)) label=Path.GetFileName(Path.GetDirectoryName(path))+" / "+label;
            var row=ExplorerNode(label,model ? "MeshIcon" : "TextureIcon",tooltip:path,color:"ExplorerAssetBrush");
            row.Tag=new ExplorerAsset(path);
            DecorateExplorerFile(row,cover ? Path.GetExtension(path).TrimStart('.').ToUpperInvariant() : "");
            explorerAssetRows.Add(path,row);
            parent.Items.Add(row);
        }
    }

    private void AddExplorerSdk(TreeViewItem headers)
    {
        var paths=SdkHeaders.All.OrderBy(p=>p,StringComparer.OrdinalIgnoreCase).ToArray();
        ExplorerGroupHeader(headers,paths.Length.ToString());
        headers.ToolTip=T("Alleen-lezen. Rechtsklik op een header om de include toe te voegen.",
            "Read-only. Right-click a header to add its include.");
        string Section(string path) => path.Contains("/detail/", StringComparison.Ordinal) ? "detail" :
            Path.GetFileName(path) switch
            {
                "sdk.h" or "commands.h" or "debug.h" => "core",
                "vehicle.h" or "garage_control.h" or "garage.h" or "motion.h" => "vehicles",
                "panel.h" or "menu.h" or "document.h" or "style.h" or "ui.h" => "hud",
                "environment.h" or "material.h" or "lighting.h" or "animation.h" or "pose.h" or "assets.h" => "art",
                "scene.h" or "level.h" or "spatial.h" or "gameplay.h" or "story.h" => "world",
                _ => "behavior"
            };
        foreach (var (key,name,icon) in new (string,string,string)[] {
            ("core",T("Basis en debug","Core and debug"),"CodeIcon"),
            ("behavior",T("Gedrag en gadgets","Behavior and gadgets"),"CharacterIcon"),
            ("vehicles",T("Voertuigen","Vehicles"),"MoveIcon"),
            ("hud",T("HUD en menu’s","HUD and menus"),"OverviewIcon"),
            ("art",T("Beeld en animatie","Art and animation"),"LightIcon"),
            ("world",T("Wereld en missies","World and missions"),"WorldIcon"),
            ("detail",T("Intern","Internal"),"ExplorerLayerIcon") })
        {
            var entries=paths.Where(path=>Section(path)==key).OrderBy(p=>Path.GetFileName(p)!="sdk.h").ToArray();
            if (entries.Length==0) continue;
            var group=ExplorerNode(name,icon);
            TrackFolder(group,"sdk/"+key,key=="core");
            ExplorerGroupHeader(group,entries.Length.ToString());
            headers.Items.Add(group);
            foreach(var path in entries)
            {
                var row=ExplorerNode(Path.GetFileName(path),"ExplorerHeaderIcon",ScriptFileAction+path,
                    key=="detail" ? T("Intern · alleen-lezen","Internal · read only") + "\n"+path :
                        "#include <"+path[SdkHeaders.Prefix.Length..]+">","Muted");
                DecorateExplorerFile(row);
                group.Items.Add(row);
            }
        }
    }
}
// A path hint or a count is optional. Give the name its natural width first,
// including after a font, DPI, pin or scrollbar change.
public sealed class ExplorerCaption : Panel
{
    private bool detailFits;
    protected override Size MeasureOverride(Size available)
    {
        if (InternalChildren.Count != 2) return default;
        var title = InternalChildren[0];
        var detail = InternalChildren[1];
        var natural = new Size(double.PositiveInfinity, double.PositiveInfinity);
        title.Measure(natural);
        detail.Measure(natural);
        detailFits = title.DesiredSize.Width + detail.DesiredSize.Width + 1 <= available.Width;
        if (title.DesiredSize.Width > available.Width) title.Measure(new Size(Math.Max(60, available.Width), available.Height));
        if (!detailFits) return title.DesiredSize;
        return new Size(title.DesiredSize.Width + detail.DesiredSize.Width,
            Math.Max(title.DesiredSize.Height, detail.DesiredSize.Height));
    }

    protected override Size ArrangeOverride(Size size)
    {
        if (InternalChildren.Count != 2) return size;
        var detail = InternalChildren[1];
        var width = detailFits ? Math.Min(size.Width, detail.DesiredSize.Width) : 0;
        InternalChildren[0].Arrange(new Rect(0, 0, size.Width - width, size.Height));
        detail.Arrange(new Rect(size.Width - width, 0, width, size.Height));
        return size;
    }
}
