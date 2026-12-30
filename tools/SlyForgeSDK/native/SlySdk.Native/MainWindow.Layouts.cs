using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using Glyph = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record WorkLayout(string Id, string Page, string Nl, string En, string Icon, int[] Default);
    private static readonly WorkLayout[] Presets =
    [
        new("world", "worlds", "Level", "World", "WorldIcon", [196, 180, 218, 98]),
        new("model", "assets", "Modellen", "Modeling", "MeshIcon", [184, 232, 276, 96]),
        new("material", "textures", "Materialen", "Materials", "TextureIcon", [184, 292, 256, 116]),
        new("code", "scripts", "Code", "Code", "CodeIcon", [244, 182, 198, 155]),
        new("environment", "worlds", "Omgeving", "Environment", "LightIcon", [242, 188, 302, 162]),
        new("gameplay", "scene", "Spelscène", "Gameplay", "ObjectsIcon", [200, 202, 260, 121]),
        new("debug", "scripts", "Foutopsporing", "Debug", "BuildIcon", [211, 176, 230, 273])
    ];
    private WorkLayout? selectedLayout;
    private bool? materialPanelBeforeLayout;
    private (GridLength Tree, GridLength Browser, GridLength Center, GridLength Details, GridLength Log)? layoutBeforeChoice;
    private ColumnDefinition TreePaneColumn => Workspace.ColumnDefinitions[0];
    private ColumnDefinition DetailPaneColumn => Workspace.ColumnDefinitions[6];

    private void InitializeWorkspaceLayouts()
    {
        WorkspaceLayoutsMenu.Items.Add(new MenuItem()); // Make a submenu available on first open.
        Workspace.SizeChanged += (_, e) =>
        {
            if (e.WidthChanged) FitWorkspacePanes();
        };
        Shell.SizeChanged += (_, e) =>
        {
            if (e.HeightChanged) FitWorkspacePanes();
        };
        Shell.AddHandler(Thumb.DragCompletedEvent, new DragCompletedEventHandler((_, e) =>
        {
            if (!e.Canceled && e.OriginalSource is GridSplitter splitter &&
                (splitter.Parent == Workspace || splitter.Parent == Shell))
                StorePaneSizes();
        }), true);
    }

    private void RefreshLayoutLabels()
    {
        var title = T("Vensterindelingen", "Workspace layouts");
        WorkspaceLayoutsMenu.Header = title;
        WorkspaceLayoutButton.ToolTip = selectedLayout is { } layout
            ? $"{title} · {T(layout.Nl, layout.En)}" : title;
        AutomationProperties.SetName(WorkspaceLayoutButton, (string)WorkspaceLayoutButton.ToolTip);
    }

    private void OpenLayoutMenu(object sender, RoutedEventArgs args)
    {
        if (args.OriginalSource == WorkspaceLayoutsMenu) FillLayoutPicker(WorkspaceLayoutsMenu);
    }

    private void ShowLayoutPicker(object sender, RoutedEventArgs args)
    {
        var popup = new ContextMenu
        {
            PlacementTarget = WorkspaceLayoutButton.IsVisible ? WorkspaceLayoutButton : SettingsMenu,
            Placement = PlacementMode.Bottom
        };
        FillLayoutPicker(popup);
        popup.IsOpen = true;
    }

    private void FillLayoutPicker(ItemsControl picker)
    {
        picker.Items.Clear();
        void Item(string header, string icon, Action click, bool allowed, string tip, bool active = false)
        {
            var row = new MenuItem
            {
                Header = header, ToolTip = tip, IsEnabled = allowed, IsChecked = active,
                Style = (Style)FindResource("ContextMenuItem"),
                Icon = new Glyph { Data = (Geometry)FindResource(icon), Style = (Style)FindResource("Glyph"),
                    Stroke = (Brush)FindResource(active ? "AccentHover" : "Text"), StrokeThickness = 1.5 }
            };
            ToolTipService.SetShowOnDisabled(row, true);
            row.Click += (_, _) => Try(click);
            picker.Items.Add(row);
        }
        foreach (var layout in Presets)
        {
            bool available = project != null || layout.Page is "worlds" or "textures" or "assets";
            var tip = !available ? T("Open of maak eerst een project.", "Open or create a project first.")
                : layout.Id switch
                {
                    "world" => T("Geef het level zoveel mogelijk ruimte.", "Make more room for the level."),
                    "model" => T("Bekijk modellen en selecteer onderdelen.", "Browse models and inspect parts."),
                    "material" => T("Vergroot de texturebibliotheek.", "Expand the texture browser."),
                    "code" => T("Geef de broncode meer ruimte.", "Make more room for source code."),
                    "environment" => T("Bekijk levelgegevens met een bredere inspector.", "Inspect level data in a wider panel."),
                    "gameplay" => T("Toon scèneobjecten naast hun eigenschappen.", "Show scene objects alongside their properties."),
                    _ => T("Vergroot de uitvoer onder de code.", "Expand the output panel below your code.")
                };
            Item(T(layout.Nl, layout.En), layout.Icon, () => ChooseLayout(layout), available, tip, layout == selectedLayout);
        }
        picker.Items.Add(new Separator());
        bool editing = selectedLayout != null && restoreWorkspaceLayout == null;
        Item(T("Paneelgroottes bewaren", "Save pane sizes"), "SaveIcon", StorePaneSizes, editing,
            T("Kies een indeling en versleep de randen. Wijzigingen worden ook automatisch bewaard.",
              "Choose a layout, then drag the dividers. Changes also save automatically."));
        Item(T("Standaardmaten herstellen", "Reset pane sizes"), "UndoIcon", ResetPaneSizes, editing,
            T("Herstel alleen de actieve indeling.", "Restore only the active layout."));
        Item(T("Oorspronkelijke indeling", "Original layout"), "OverviewIcon", DisableLayout, editing,
            T("Gebruik voor dit scherm de oorspronkelijke indeling.", "Use the original layout for this screen."));
    }

    private void ChooseLayout(WorkLayout layout)
    {
        if (restoreWorkspaceLayout != null) ToggleEditorFocus();
        // Keep the selected model, world and text buffer alive for same-page changes.
        if (current != layout.Page) Show(layout.Page);
        if (current != layout.Page) return;
        settings.PageLayouts[current] = layout.Id;
        RestoreWorkspacePreset();
        WriteSettings();
    }

    private void RestoreWorkspacePreset()
    {
        if (restoreWorkspaceLayout != null || !settings.PageLayouts.TryGetValue(current, out var choice)) return;
        var layout = Presets.FirstOrDefault(p => p.Page == current && p.Id == choice);
        if (layout == null) return;
        layoutBeforeChoice ??= (TreePaneColumn.Width, BrowserColumn.Width, PreviewColumn.Width,
            DetailPaneColumn.Width, beforeLevelConsole?.Output ?? Shell.RowDefinitions[4].Height);
        if (layout.Id == "model" && selectedLayout != layout && !BrowsingOriginalCharacters
            && rigAnimationClip == null && (ActualHeight < 820 || PreviewDock.ActualHeight < 535))
        {
            materialPanelBeforeLayout = SurfaceTools.Visibility == Visibility.Visible;
            SetSurfaceTools(false);
        }
        selectedLayout = layout;
        FitWorkspacePanes();
        RefreshLayoutLabels();
    }

    private void LeaveWorkspaceLayout()
    {
        if (layoutBeforeChoice is not { } previous) return;
        layoutBeforeChoice = null;
        if (materialPanelBeforeLayout is bool restore)
        {
            if (surfaceBeforeCharacters.HasValue) surfaceBeforeCharacters = restore;
            else if (surfaceToolsBeforeAnimation.HasValue) surfaceToolsBeforeAnimation = restore;
            else SetSurfaceTools(restore);
            materialPanelBeforeLayout = null;
        }
        selectedLayout = null;
        TreePaneColumn.Width = previous.Tree;
        BrowserColumn.Width = previous.Browser;
        PreviewColumn.Width = previous.Center;
        DetailPaneColumn.Width = previous.Details;
        if (!cameraOptIn)
        {
            if (beforeLevelConsole is { } console) beforeLevelConsole = (console.Split, previous.Log, console.Visibility);
            else Shell.RowDefinitions[4].Height = previous.Log;
        }
        RefreshLayoutLabels();
    }

    private void DisableLayout()
    {
        settings.PageLayouts.Remove(current);
        LeaveWorkspaceLayout();
        WriteSettings();
    }

    private void ResetPaneSizes()
    {
        if (selectedLayout == null) return;
        settings.PaneSizes.Remove(selectedLayout.Id);
        FitWorkspacePanes();
        WriteSettings();
    }

    private void StorePaneSizes()
    {
        if (selectedLayout is not { } preset || restoreWorkspaceLayout != null || !Workspace.IsVisible) return;
        var size = new[] { TreePaneColumn.ActualWidth, BrowserColumn.ActualWidth,
            DetailPaneColumn.ActualWidth, Shell.RowDefinitions[4].ActualHeight };
        settings.PaneSizes[preset.Id] = size.Select((v, i) =>
            v < 1 ? preset.Default[i] : (int)Math.Round(v)).ToArray();
        FitWorkspacePanes();
        WriteSettings();
    }

    private void FitWorkspacePanes()
    {
        if (selectedLayout is not { } layout || restoreWorkspaceLayout != null || !Workspace.IsVisible) return;
        if (!settings.PaneSizes.TryGetValue(layout.Id, out var sizes) || sizes is not { Length: 4 }
            || sizes.Any(value => value is <= 0 or > 16384)) sizes = layout.Default;
        // Reserve a working viewport across DPI, narrow screens and monitor changes.
        var width = Workspace.ActualWidth > 0 ? Workspace.ActualWidth : ActualWidth - 6;
        ColumnDefinition[] panes = [TreePaneColumn, BrowserColumn, DetailPaneColumn];
        var min = panes.Sum(p => p.MinWidth);
        var available = Math.Max(0, width - Math.Max(PreviewColumn.MinWidth, Math.Min(540, width * .39)) - 14 - min);
        var extras = panes.Select((pane, i) => Math.Max(0, sizes[i] - pane.MinWidth)).ToArray();
        var ratio = Math.Min(1, available / Math.Max(1, extras.Sum()));
        for (int i = 0; i < panes.Length; ++i)
            panes[i].Width = new GridLength(panes[i].MinWidth + Math.Floor(extras[i] * ratio));
        PreviewColumn.Width = new GridLength(1, GridUnitType.Star);
        if (beforeLevelConsole == null && !cameraOptIn)
            Shell.RowDefinitions[4].Height = new GridLength(Math.Clamp(sizes[3], 90, Math.Max(90, (int)Shell.ActualHeight - 475)));
    }
}
