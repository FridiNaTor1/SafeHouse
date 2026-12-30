using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Action? restoreWorkspaceLayout;
    private (GridLength Split, GridLength Output, Visibility Visibility)? beforeLevelConsole;
    private GridLength levelConsoleHeight = new(144);
    private bool studioLevelPanels, reopenLevelConsole;
    private Action? restoreLevelHeader;
    private bool CompactLevel => beforeLevelConsole != null && (!studioLevelPanels || restoreWorkspaceLayout != null);

    private void EnterLevelCanvas()
    {
        if (beforeLevelConsole is not null || restoreWorkspaceLayout is not null || current != "worlds") return;
        beforeLevelConsole = (Shell.RowDefinitions[3].Height, Shell.RowDefinitions[4].Height, OutputWorkspace.Visibility);
        studioLevelPanels = reopenLevelConsole = false;
        SetLevelConsole(false);
    }

    private void LeaveLevelCanvas()
    {
        if (beforeLevelConsole is not { } previous || restoreWorkspaceLayout is not null) return;
        if (OutputWorkspace.IsVisible && Shell.RowDefinitions[4].ActualHeight >= 72)
            levelConsoleHeight = Shell.RowDefinitions[4].Height;
        Shell.RowDefinitions[3].Height = previous.Split;
        Shell.RowDefinitions[4].Height = previous.Output;
        OutputWorkspace.Visibility = previous.Visibility;
        beforeLevelConsole = null;
        UpdateLevelHeader();
    }

    private void BackFromLevel(object sender, RoutedEventArgs args) => Run(project == null ? "home" : "overview");

    private void ToggleLevelPanels(object sender, RoutedEventArgs args)
    {
        if (beforeLevelConsole == null) return;
        if (restoreWorkspaceLayout != null) ToggleEditorFocus();
        if (studioLevelPanels) reopenLevelConsole = OutputWorkspace.IsVisible;
        studioLevelPanels = !studioLevelPanels;
        SetLevelConsole(studioLevelPanels && reopenLevelConsole);
        UpdateLiveWorldColumns();
        SyncNativeWorldFocus();
    }

    private void UpdateLevelLabels()
    {
        LevelHeaderPanelsLabel.Text = T("Panelen", "Panels");
        LevelHeaderChooseLabel.Text = T("Levels", "Levels");
        LevelHeaderChoose.ToolTip = T("Ander level openen", "Open another level");
        LevelHeaderPlayKey.Text = ShortcutKey("playtest");
        LevelHeaderPlayText.Text = T("Spelen", "Play");
        LevelHeaderPanels.ToolTip = T("Toon Projectverkenner, levelgereedschap en consoleknop",
            "Show Project Explorer, level tools and console toggle");
        LevelHeaderCompact.Content = T("Compacte level-editor", "Compact level editor");
        LevelPanelsMenu.Header = studioLevelPanels ? LevelHeaderCompact.Content : T("Studio-panelen tonen", "Show Studio panels");
        LevelHeaderBack.ToolTip = T("Terug naar Studio", "Back to Studio");
        LevelHeaderFocus.ToolTip = T("Volledig werkvlak", "Full canvas") + " · " + ShortcutKey("focus-editor");
        LevelExitFocus.Content = T("Focus verlaten", "Exit focus") + "  ·  " + ShortcutKey("focus-editor");
        foreach (var button in LevelHeaderFiles.Children.OfType<Button>().Concat(LevelHeaderView.Children.OfType<Button>()))
            AutomationProperties.SetName(button, button.ToolTip?.ToString() ?? button.Tag?.ToString() ?? "");
    }

    // The DLL owns its inventory, scene tree and inspector. Span the existing
    // columns without resizing them so the user's splitter positions survive.
    private void UpdateLevelHeader()
    {
        bool compact = CompactLevel, focus = compact && restoreWorkspaceLayout != null;
        // A click in the child viewport can move keyboard focus away from WPF.
        LevelExitFocus.Visibility = focus ? Visibility.Visible : Visibility.Collapsed;
        LevelPanelsMenu.Visibility = beforeLevelConsole != null ? Visibility.Visible : Visibility.Collapsed;
        LevelHeaderCompact.Visibility = beforeLevelConsole != null && !compact ? Visibility.Visible : Visibility.Collapsed;
        if (compact)
        {
            if (restoreLevelHeader == null)
            {
                var menuHeight = Shell.RowDefinitions[0].Height;
                var toolsHeight = Shell.RowDefinitions[1].Height;
                var menuMargin = StudioMenu.Margin;
                var menuBrush = StudioMenu.Background;
                var workspaceMargin = Workspace.Margin;
                var levelMargin = WorldWorkspace.Margin;
                var borders = new[] { PreviewDock, WorldWorkspace, WorldLivePane }.Select(b => (Box: b, b.BorderThickness)).ToArray();
                var controls = new FrameworkElement[] { MainToolbar, StudioMenu, DocumentHeading, LegacyLevelHeading }
                    .Select(c => (Control: c, c.Visibility)).ToArray();
                var tree = ProjectExplorerDock.Visibility;
                var splitter = ProjectExplorerSplit.Visibility;
                restoreLevelHeader = () =>
                {
                    Shell.RowDefinitions[0].Height = menuHeight;
                    Shell.RowDefinitions[1].Height = toolsHeight;
                    StudioMenu.Margin = menuMargin;
                    StudioMenu.Background = menuBrush;
                    Workspace.Margin = workspaceMargin;
                    WorldWorkspace.Margin = levelMargin;
                    foreach (var (box, border) in borders) box.BorderThickness = border;
                    foreach (var (control, visibility) in controls) control.Visibility = visibility;
                    // Entering F11 from expanded panels already has a separate
                    // visibility snapshot, restored by ToggleEditorFocus.
                    if (!focus)
                    {
                        ProjectExplorerDock.Visibility = tree;
                        ProjectExplorerSplit.Visibility = splitter;
                    }
                    LevelHeader.Visibility = Visibility.Collapsed;
                };
                StudioMenu.Margin = new Thickness(222,0,0,0);
                StudioMenu.Background = new SolidColorBrush(Color.FromRgb(16, 23, 42));
                Workspace.Margin = WorldWorkspace.Margin = new Thickness(0);
                foreach (var (box, _) in borders) box.BorderThickness = new Thickness(0);
            }
            Shell.RowDefinitions[0].Height = new GridLength(focus ? 0 : 29);
            Shell.RowDefinitions[1].Height = new GridLength(focus ? 0 : 43);
            MainToolbar.Visibility = DocumentHeading.Visibility = LegacyLevelHeading.Visibility =
                ProjectExplorerDock.Visibility = ProjectExplorerSplit.Visibility = Visibility.Collapsed;
            StudioMenu.Visibility = LevelHeader.Visibility = focus ? Visibility.Collapsed : Visibility.Visible;
        }
        else
        {
            restoreLevelHeader?.Invoke();
            restoreLevelHeader = null;
        }
        UpdateLevelLabels();
        UpdateWorldSelectionStrip();
    }

    private void ToggleWorldOutput(object sender, RoutedEventArgs args)
    {
        if (beforeLevelConsole is not null && restoreWorkspaceLayout is null)
            SetLevelConsole(OutputWorkspace.Visibility != Visibility.Visible || Shell.RowDefinitions[4].ActualHeight < 72);
    }

    private void SetLevelConsole(bool show)
    {
        if (!show && OutputWorkspace.IsVisible && Shell.RowDefinitions[4].ActualHeight >= 72)
            levelConsoleHeight = Shell.RowDefinitions[4].Height;
        Shell.RowDefinitions[3].Height = new GridLength(show ? 4 : 0);
        Shell.RowDefinitions[4].Height = show ? levelConsoleHeight : new GridLength(0);
        OutputWorkspace.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        UpdateLevelConsoleButton();
    }

    private void UpdateLevelConsoleButton()
    {
        WorldOutput.Visibility = restoreWorkspaceLayout is null ? Visibility.Visible : Visibility.Collapsed;
        bool shown = OutputWorkspace.Visibility == Visibility.Visible;
        WorldOutputLabel.Text = T("Console", "Console");
        WorldOutput.ToolTip = shown ? T("Verberg de console", "Hide output") : T("Toon de console", "Show output");
        SetToolbarActive(WorldOutput, shown);
    }

    private bool CanFocusEditor => current is "worlds" or "scene" or "scripts"
        || current == "assets" && (rigPreview is not null || restoreWorkspaceLayout is not null);
    private bool InAnimationWorkspace => current == "assets" && restoreWorkspaceLayout is not null;

    private void UpdateEditorFocusButton()
    {
        if (beforeLevelConsole != null) UpdateLevelLabels();
        var title = current == "assets"
            ? InAnimationWorkspace ? T("Terug naar assets", "Back to assets")
                : rigAnimationSource is null ? T("Skeleteditor", "Skeleton editor") : T("Animatie-editor", "Animation editor")
            : restoreWorkspaceLayout is null ? T("Vergroot editor", "Expand editor") : T("Herstel panelen", "Restore panels");
        UpdatePreviewEditButton();
        FocusEditorMenu.Header = title;
        FocusEditorMenu.IsEnabled = CanFocusEditor;
        FocusEditorButton.Content = title;
        FocusEditorButton.Style = (Style)FindResource(current == "assets" ? "Primary" : "Quiet");
        FocusEditorButton.ToolTip = $"{title} · {ShortcutKey("focus-editor")}";
        FocusEditorButton.Visibility = CanFocusEditor ? Visibility.Visible : Visibility.Collapsed;
    }

    private void ToggleEditorFocus()
    {
        if (!CanFocusEditor) return;
        if (restoreWorkspaceLayout is { } restore)
        {
            restore();
            restoreWorkspaceLayout = null;
        }
        else
        {
            var assets = current == "assets";
            var inspector = Workspace.ColumnDefinitions[Grid.GetColumn(InspectorDock)];
            var inspectorWidth = inspector.Width;
            var columns = Workspace.ColumnDefinitions.Cast<ColumnDefinition>()
                .Where((column, index) => column != PreviewColumn && (!assets || index is not (5 or 6)))
                .Select(column => (Column: column, column.Width, column.MinWidth)).ToArray();
            var rows = new[] { Shell.RowDefinitions[3], Shell.RowDefinitions[4] }
                .Select(row => (Row: row, row.Height)).ToArray();
            var panels = Workspace.Children.OfType<UIElement>()
                .Where(panel => panel != PreviewDock && (!assets || panel != InspectorSplit && panel != InspectorDock))
                .Concat(Shell.Children.OfType<UIElement>().Where(panel => Grid.GetRow(panel) is 3 or 4))
                .Select(panel => (Panel: panel, panel.Visibility)).ToArray();
            restoreWorkspaceLayout = () =>
            {
                foreach (var (column, width, minimum) in columns) { column.MinWidth = minimum; column.Width = width; }
                if (assets) inspector.Width = inspectorWidth;
                foreach (var (row, height) in rows) row.Height = height;
                foreach (var (panel, visibility) in panels) panel.Visibility = visibility;
            };
            foreach (var (column, _, _) in columns) { column.MinWidth = 0; column.Width = new GridLength(0); }
            foreach (var (row, _) in rows) row.Height = new GridLength(0);
            foreach (var (panel, _) in panels) panel.Visibility = Visibility.Collapsed;
            if (assets) inspector.Width = new GridLength(Math.Clamp(ActualWidth * 0.235, 250, 300));
            if (assets && RigClipChoices.SelectedIndex == 0 && RigClipChoices.Items.Count > 1)
                RigClipChoices.SelectedIndex = 1;
        }
        if (current == "worlds" && LiveWorldVisible)
        {
            UpdateLiveWorldColumns();
            UpdateLevelConsoleButton();
            SyncNativeWorldFocus();
        }
        else LeaveLevelCanvas();
        UpdateEditorFocusButton();
        if (current == "assets")
        {
            RefreshAnimationWorkspaceLayout();
            if (InAnimationWorkspace)
                Dispatcher.InvokeAsync(() => RigPanel.BringIntoView(), DispatcherPriority.Loaded);
        }
        if (current == "scene") Dispatcher.InvokeAsync(RefreshSelectionBox, DispatcherPriority.Background);
    }
}
