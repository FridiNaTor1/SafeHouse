using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using GlyphPath = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenExplorerMenu(object sender, ContextMenuEventArgs e)
    {
        bool keyboard = e.CursorLeft < 0 && e.CursorTop < 0;
        var node = FindExplorerNode(e.OriginalSource as DependencyObject)
            ?? (keyboard ? ProjectTree.SelectedItem as TreeViewItem : null);
        if (node is { ContextMenu: null, Tag: string source } && source.StartsWith(ScriptFileAction, StringComparison.Ordinal))
        {
            var commands = new ContextMenu { PlacementTarget = node, Placement = keyboard ? PlacementMode.Bottom : PlacementMode.MousePoint };
            AddExplorerFileActions(commands, source[ScriptFileAction.Length..], true);
            e.Handled = true;
            commands.IsOpen = true;
            return;
        }
        // Keep menus provided by existing tree branches, such as the Scripts folder.
        for (var ancestor = node; ancestor is not null; ancestor = ItemsControl.ItemsControlFromItemContainer(ancestor) as TreeViewItem)
            if (ancestor.ContextMenu is not null) return;

        var menu = ProjectTree.ContextMenu;
        menu.Items.Clear();
        if (node is not null) AddExplorerActions(menu, node);
        e.Handled = menu.Items.Count == 0;
    }

    private TreeViewItem? FindExplorerNode(DependencyObject? element)
    {
        while (element is not null && element != ProjectTree)
        {
            if (element is TreeViewItem item) return item;
            element = element is Visual or Visual3D ? VisualTreeHelper.GetParent(element)
                : LogicalTreeHelper.GetParent(element);
        }
        return null;
    }

    private void AddExplorerActions(ContextMenu menu, TreeViewItem node)
    {
        if (node.Tag is SafeHouseInstallations.World world)
        {
            AddWorldExplorerActions(menu, world);
            return;
        }

        if (ReferenceEquals(ItemsControl.ItemsControlFromItemContainer(node), ProjectTree))
        {
            if (project is null)
            {
                AddExplorerAction(menu, T("Nieuw project…", "New project…"), "NewIcon", () => Run("new"));
                AddExplorerAction(menu, T("Open project…", "Open project…"), "FolderIcon", () => Run("open"));
                return;
            }
            AddExplorerAction(menu, T("Project opslaan", "Save project"), "SaveIcon", () => Run("save"));
            AddExplorerAction(menu, T("Controleer project", "Validate project"), "BuildIcon", () => Run("validate"));
            menu.Items.Add(new Separator());
            var folder = projectPath is { } path ? Path.GetDirectoryName(path) : null;
            AddExplorerAction(menu, T("Open projectmap", "Open project folder"), "FolderIcon", () =>
            {
                using var process = Process.Start(new ProcessStartInfo(folder!) { UseShellExecute = true });
            }, Directory.Exists(folder), T("Sla het project op om de projectmap te kunnen openen.",
                "Save the project to open its folder."));
            return;
        }

        switch (node.Tag)
        {
            case ExplorerAsset asset:
                AddExplorerFileActions(menu, asset.Path, false);
                break;
            case SceneItem instance:
                SelectExplorerSceneItem(instance);
                PopulateSceneMenu(menu, instance);
                break;
            case "scene":
                PopulateSceneMenu(menu, null);
                break;
            case "assets":
                AddExplorerAction(menu, T("Open modellen", "Open models"), "MeshIcon", () => Run("assets"));
                AddExplorerAction(menu, T("Importeer GLB…", "Import GLB…"), "NewIcon", () => Run("import"));
                break;
            case "textures":
                AddExplorerAction(menu, T("Open texturen", "Open textures"), "TextureIcon", () => Run("textures"));
                AddExplorerAction(menu, T("Importeer PNG…", "Import PNG…"), "NewIcon", () =>
                {
                    Show("textures");
                    Run("texture-import");
                });
                break;
            case "characters":
                AddExplorerAction(menu, T("Open personages", "Open characters"), "CharacterIcon", () => Run("characters"));
                break;
            case null when node.Items.OfType<TreeViewItem>().Any(item => Equals(item.Tag, "assets")):
                AddExplorerAction(menu, T("Open modellen", "Open models"), "MeshIcon", () => Run("assets"));
                AddExplorerAction(menu, T("Open texturen", "Open textures"), "TextureIcon", () => Run("textures"));
                AddExplorerAction(menu, T("Open personages", "Open characters"), "CharacterIcon", () => Run("characters"));
                break;
        }
    }


    private void AddExplorerFileActions(ContextMenu menu, string path, bool source)
    {
        if (source)
        {
            AddExplorerAction(menu, T("Open in editor", "Open in editor"), "CodeIcon", () => OpenText(path));
            if (HasWorldMap && path == WorldMap.SourcePath)
                AddExplorerAction(menu, WorldMapAction, "WorldIcon", OpenWorldMap, guestCancellation == null);
            if (HasPatrols && path is PatrolRoutes.SourcePath or WorldMap.SourcePath)
                AddExplorerAction(menu, PatrolAction, "WorldIcon", OpenPatrols, guestCancellation == null);
            if ((HasHudDesign && path is HudLayout.HeaderPath or HudLayout.MainPath or HudLayout.ScriptPath) || (HasVehicleHud && path == GuestWorkspace.CppMain))
                AddExplorerAction(menu, HudDesignerAction, "OverviewIcon", OpenHudDesigner);
            if (CanFloatCode(path))
                AddExplorerAction(menu, T("Bewerk in extra venster", "Edit in another window"), "CopyIcon", () => OpenSourceWindow(path));
            if (IsGuestProject && path == GuestWorkspace.Manifest)
                AddExplorerAction(menu, T("Rechten en mods…", "Permissions and mods…"), "BuildIcon", EditGuestDependencies);
            else if (ModValueForm.IsTarget(path))
            {
                AddExplorerAction(menu, T("Waardenformulier…", "Values form…"), "BuildIcon", () => OpenModValueForm(path));
                AddExplorerAction(menu, T("Ontwerp waardenformulier…", "Design values form…"), "OverviewIcon", () => EditModValueForm(path));
            }
            if (IsLuaSource(path)) AddLuaLibrariesMenu(menu);
        }
        else
        {
            AddExplorerAction(menu, T("Open in Assets", "Open in Assets"), "ViewportIcon", () => PreviewExplorerAsset(path));
            if (path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase))
            {
                if (CanEditProjectMesh(path))
                    AddExplorerAction(menu, T("Model bewerken…", "Edit model…"), "MeshIcon", () => EditProjectMesh(path));
                if (!IsLinkedVehicleAsset(path)) AddExplorerAction(menu, T("Voeg toe aan scène", "Add to scene"), "AddIcon", () =>
                {
                    PreviewExplorerAsset(path);
                    if (GalleryAdd.IsEnabled) AddSelectedAsset();
                });
            }
            else
                AddExplorerAction(menu, T("Bewerk in foto-editor…", "Edit in image editor…"), "TextureIcon", () => BeginTextureEdit(PreviewExplorerAsset(path)));
        }

        menu.Items.Add(new Separator());
        AddExplorerShortcuts(menu,path,source);
        AddExplorerAction(menu, T("Kopieer relatief pad", "Copy relative path"), "CopyIcon", () => Clipboard.SetText(path));
        if (IsGuestProject && guestWorkspace is { } ws && (GuestWorkspace.Source(path) || path == GuestWorkspace.Manifest
            || GuestLibrary.AssetName(path) || BehaviorAssets(project, Path.GetExtension(path)).Contains(path)))
        {
            AddExplorerAction(menu, T("Open bovenliggende map", "Open containing folder"), "FolderIcon", () =>
            {
                var folder = Path.GetDirectoryName(ws.Safe(path))!;
                if (Directory.Exists(folder)) Process.Start(new ProcessStartInfo(folder) { UseShellExecute = true })?.Dispose();
            });
        }
    }

    private ContextMenu ExplorerSourceMenu()
    {
        if (!IsGuestProject) return CreateSourceMenu();
        var menu = new ContextMenu();
        AddExplorerAction(menu, T("Nieuwe C++-klasse…","New C++ class…"), "ExplorerClassIcon", NewExplorerClass);
        AddExplorerAction(menu, T("Nieuwe C++-bron…", "New C++ source…"), "CodeIcon", () => NewSource(".cpp"));
        AddExplorerAction(menu, T("Nieuwe C++-header…", "New C++ header…"), "BookIcon", () => NewSource(".hpp"));
        if (HasWorldMap) AddExplorerAction(menu, WorldMapAction, "WorldIcon", OpenWorldMap, guestCancellation == null);
        if (HasPatrols) AddExplorerAction(menu, PatrolAction, "WorldIcon", OpenPatrols, guestCancellation == null);
        AddExplorerAction(menu, T("Importeer bronbestand…", "Import source file…"), "FolderIcon", ImportScript);
        if (HasEventEntryPoint)
            AddExplorerAction(menu, (string)EventBindingMenu.Header, "CodeIcon", () => Run("runtime-assist"), guestCancellation == null);
        if (HasHudDesign || HasVehicleHud) AddExplorerAction(menu, HudDesignerAction, "OverviewIcon", OpenHudDesigner);
        AddExplorerAction(menu, ModelBindingsCaption, "MeshIcon", () => Run("model-bindings"), CanGenerateModelBindings);
        menu.Items.Add(new Separator());
        AddExplorerAction(menu, T("Rechten en mods…", "Permissions and mods…"), "ExplorerShieldIcon", EditGuestDependencies);
        AddExplorerAction(menu,"Game API…","BookIcon",()=>Run("explorer-api"));
        return menu;
    }

    private void AddWorldExplorerActions(ContextMenu menu, SafeHouseInstallations.World world)
    {
        if (activeInstallation is not { } game || !game.Worlds.Contains(world)) return;

        bool editable = world.Code is not ("dvd_menu" or "sampler_menu") && SafeHouseWorldEditorModule.IsInstalled;
        AddExplorerAction(menu, T("Open 3D-editor", "Open 3D editor"), "ViewportIcon", () =>
        {
            if (activeInstallation != game) return;
            Show("worlds");
            if (activeWorld == world) ShowNativeWorldTab();
            else OpenWorldSelection(world, preferEditor: true);
        }, editable, T("Dit level heeft geen 3D-editor in deze SDK-build.", "The 3D editor is unavailable for this level."));
        var hasLevelEdits = SafeHouseNativeWorldProject.Count(project, game, world) > 0 ||
            nativeWorldSession is { Ready: true, RuntimeDirty: true } pending && pending.World == world && pending.Game.Region == game.Region;
        if (IsGuestProject && world.Code is not ("dvd_menu" or "sampler_menu"))
            AddGuestRegionalActions(menu, game, world, editable, hasLevelEdits);
        if (hasLevelEdits && CanCopyGuestLevel)
            AddExplorerAction(menu, (string)NewGuestLevelMenu.Header, "CodeIcon", () => Run("guest-level-copy"),
                NewGuestLevelMenu.IsEnabled, (string)NewGuestLevelMenu.ToolTip);
        AddExplorerAction(menu, T("Bekijk objecten", "Browse objects"), "ObjectsIcon", () =>
        {
            if (SelectLevel()) ShowWorldTab(map: false);
        });
        AddExplorerAction(menu, T("Bekijk levelscripts", "Browse level scripts"), "CodeIcon", () =>
        {
            if (SelectLevel()) Run("level-scripts");
        });
        string playtestHint = playtestRunning
            ? T("Sluit de huidige playtest om dit level te testen.", "Close the current playtest to test this level.")
            : T("Playtest vereist een SafeHouse-runtime.", "Playtest needs a SafeHouse runtime.");
        var wrongLevel = IsGuestProject && RequiresOriginalLevel && !hasLevelEdits;
        if (wrongLevel) playtestHint = GuestLevelTestHint;
        AddExplorerAction(menu, T("Test dit level", "Playtest this level"), "PlayIcon", () =>
        {
            if (activeInstallation == game) StartPlaytest(world);
        }, !playtestRunning && !wrongLevel && File.Exists(PlaytestInstallation(game, false, world).RuntimePath), playtestHint);

        bool SelectLevel()
        {
            if (activeInstallation != game || (activeWorld != world && !CanCloseNativeWorld())) return false;
            Show("worlds");
            if (activeWorld != world) DisplayWorld(world);
            return true;
        }
    }

    private void AddExplorerAction(ContextMenu menu, string title, string glyph, Action action,
        bool enabled = true, string? disabledReason = null)
    {
        var item = new MenuItem
        {
            Header = title,
            IsEnabled = enabled,
            Icon = new GlyphPath { Style = (Style)FindResource("Glyph"), Data = (Geometry)FindResource(glyph) }
        };
        if (!enabled && disabledReason is not null)
        {
            item.ToolTip = disabledReason;
            ToolTipService.SetShowOnDisabled(item, true);
        }
        item.Click += (_, _) => Try(action);
        menu.Items.Add(item);
    }
}
