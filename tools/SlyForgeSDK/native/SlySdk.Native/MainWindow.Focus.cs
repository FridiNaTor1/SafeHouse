using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Action? restoreWorkspaceLayout;
    private bool CanFocusEditor => current is "worlds" or "scene" or "scripts";

    private void UpdateEditorFocusButton()
    {
        var title = restoreWorkspaceLayout is null ? T("Vergroot editor", "Expand editor")
            : T("Herstel panelen", "Restore panels");
        FocusEditorMenu.Header = title;
        FocusEditorMenu.IsEnabled = CanFocusEditor;
        FocusEditorButton.Content = title;
        FocusEditorButton.ToolTip = $"{title} · F11";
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
            var columns = Workspace.ColumnDefinitions.Cast<ColumnDefinition>().Where(column => column != PreviewColumn)
                .Select(column => (Column: column, column.Width, column.MinWidth)).ToArray();
            var rows = new[] { Shell.RowDefinitions[3], Shell.RowDefinitions[4] }
                .Select(row => (Row: row, row.Height)).ToArray();
            var panels = Workspace.Children.OfType<UIElement>().Where(panel => panel != PreviewDock)
                .Concat(Shell.Children.OfType<UIElement>().Where(panel => Grid.GetRow(panel) is 3 or 4))
                .Select(panel => (Panel: panel, panel.Visibility)).ToArray();
            restoreWorkspaceLayout = () =>
            {
                foreach (var (column, width, minimum) in columns) { column.MinWidth = minimum; column.Width = width; }
                foreach (var (row, height) in rows) row.Height = height;
                foreach (var (panel, visibility) in panels) panel.Visibility = visibility;
            };
            foreach (var (column, _, _) in columns) { column.MinWidth = 0; column.Width = new GridLength(0); }
            foreach (var (row, _) in rows) row.Height = new GridLength(0);
            foreach (var (panel, _) in panels) panel.Visibility = Visibility.Collapsed;
        }
        if (current == "worlds" && LiveWorldVisible) UpdateLiveWorldColumns();
        UpdateEditorFocusButton();
        if (current == "scene") Dispatcher.InvokeAsync(RefreshSelectionBox, DispatcherPriority.Background);
    }
}
