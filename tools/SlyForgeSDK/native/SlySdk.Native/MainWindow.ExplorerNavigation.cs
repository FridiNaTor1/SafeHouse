using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void ApplyExplorerTypography()
    {
        ProjectTree.FontSize = ExplorerResults.FontSize = Math.Clamp(FontSize + 2, 12, 17);
        ExplorerSearch.FontSize = ExplorerSearchHint.FontSize = Math.Clamp(FontSize + 1, 12, 16);
        ProjectExplorerHeading.FontSize = ProjectTree.FontSize;
        if (scopeButtons.Count > 0) FitExplorerControls();
    }

    private bool HandleExplorerFind(KeyEventArgs e)
    {
        if (e.Key != Key.F || Keyboard.Modifiers != ModifierKeys.Control ||
            !ProjectExplorerDock.IsKeyboardFocusWithin || !ExplorerSearch.IsVisible) return false;
        ExplorerSearch.Focus();
        ExplorerSearch.SelectAll();
        return e.Handled = true;
    }

    private bool IsLiveExplorerNode(TreeViewItem row)
    {
        for (TreeViewItem? item = row; item != null; item = LogicalTreeHelper.GetParent(item) as TreeViewItem)
            if (item == liveSceneBranch || item == activeLevelScripts) return true;
        return false;
    }

    private void RefreshExplorerShortcutHints()
    {
        if (ProjectTree.Items.Count == 0 || ProjectTree.Items[0] is not TreeViewItem root) return;
        Visit(root);
        void Visit(TreeViewItem row)
        {
            if (row == liveSceneBranch || row == activeLevelScripts) return;
            if (row.Tag is string action && action is "new" or "open" or "overview" or "scripts" or "assets" or "docs" or "help-api"
                && row.Header is ExplorerEntry header && header.Detail.Length != 0 && row != root)
            {
                var key = ShortcutKey(action == "docs" ? "getting-started" : action);
                row.Header = header with { Detail = key };
                if (action is not ("docs" or "help-api")) row.ToolTip = $"{header.Label} · {key}";
            }
            foreach (var child in row.Items.OfType<TreeViewItem>()) Visit(child);
        }
    }

    private void TypeInProjectTree(object sender, TextCompositionEventArgs e)
    {
        if (e.Handled || Keyboard.Modifiers is not (ModifierKeys.None or ModifierKeys.Shift)
            || string.IsNullOrWhiteSpace(e.Text) || e.Text.Any(char.IsControl)
            || ProjectTree.SelectedItem is TreeViewItem selectedNode && IsLiveExplorerNode(selectedNode)) return;
        e.Handled = true;
        ExplorerSearch.Focus();
        ExplorerSearch.Text = e.Text;
        ExplorerSearch.CaretIndex = e.Text.Length;
    }

    private static void BringExplorerHeaderIntoView(TreeViewItem node)
    {
        if (node.Template?.FindName("PART_Header", node) is FrameworkElement header) header.BringIntoView();
        else node.BringIntoView(new Rect(0, 0, node.ActualWidth, Math.Min(30, node.ActualHeight)));
    }

    private void FocusExplorerSelection(TreeViewItem? target = null)
    {
        target ??= ProjectTree.SelectedItem is TreeViewItem { IsVisible: true } selectedNode
            ? selectedNode : ProjectTree.Items.OfType<TreeViewItem>().FirstOrDefault();
        if (target == null) return;
        bool previous = updatingProjectTree;
        updatingProjectTree = true;
        try
        {
            target.IsSelected = true;
            target.Focus();
            BringExplorerHeaderIntoView(target);
        }
        finally { updatingProjectTree = previous; }
    }

    // Arrow keys only browse. A regular TreeView activates the selected node,
    // which would launch a dialog or load a different level at every step.
    private bool MoveExplorerSelection(TreeViewItem node, Key key)
    {
        if (key is not (Key.Home or Key.End or Key.Left or Key.Right or Key.Up or Key.Down)) return false;
        if (node.HasItems && ((key == Key.Left && node.IsExpanded) || (key == Key.Right && !node.IsExpanded)))
        {
            node.IsExpanded = !node.IsExpanded;
            return true;
        }
        var target = key switch
        {
            Key.Home => Edge(ProjectTree, true),
            Key.End => Last(Edge(ProjectTree, false)),
            Key.Left => Parent(node),
            Key.Right => Edge(node, true),
            Key.Up => Last(Sibling(node, -1)) ?? Parent(node),
            _ => Next(node)
        };
        if (target != null) FocusExplorerSelection(target);
        return true;

        static TreeViewItem? Parent(TreeViewItem row) => LogicalTreeHelper.GetParent(row) as TreeViewItem;
        static TreeViewItem? Edge(ItemsControl owner, bool first)
        {
            var children = owner.Items.OfType<TreeViewItem>().Where(item => item.Visibility == Visibility.Visible);
            return first ? children.FirstOrDefault() : children.LastOrDefault();
        }
        static TreeViewItem? Last(TreeViewItem? row)
        {
            while (row is { IsExpanded: true } && Edge(row, false) is { } child) row = child;
            return row;
        }
        static TreeViewItem? Sibling(TreeViewItem row, int direction)
        {
            if (Parent(row) is not { } parent) return null;
            for (var i = parent.Items.IndexOf(row) + direction; i >= 0 && i < parent.Items.Count; i += direction)
                if (parent.Items[i] is TreeViewItem { Visibility: Visibility.Visible } sibling) return sibling;
            return null;
        }
        static TreeViewItem? Next(TreeViewItem start)
        {
            if (start.IsExpanded && Edge(start, true) is { } child) return child;
            for (TreeViewItem? row = start; row != null; row = Parent(row))
                if (Sibling(row, 1) is { } adjacent) return adjacent;
            return null;
        }
    }
}
