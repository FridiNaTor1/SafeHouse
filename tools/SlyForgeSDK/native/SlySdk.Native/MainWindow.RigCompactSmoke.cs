using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static async Task CheckRigCompactActions(RigWorkshop editor)
    {
        static void Visible(Button button, ScrollViewer pane)
        {
            var p = button.TranslatePoint(new Point(),pane);
            CheckRigSource(button.IsVisible && button.IsEnabled && button.ActualHeight > 0 && button.ActualWidth > 0 &&
                p.X >= -0.5 && p.Y >= -0.5 && p.X + button.ActualWidth <= pane.ViewportWidth + 0.5 &&
                p.Y + button.ActualHeight <= pane.ViewportHeight + 0.5,
                $"{button.Name} clipped in {pane.Name} at {p} ({button.RenderSize} vs {pane.ViewportWidth} × {pane.ViewportHeight})");
        }
        static async Task Reach(ScrollViewer pane, Button button, Control from, FocusNavigationDirection direction)
        {
            pane.ScrollToBottom();
            await Dispatcher.Yield(DispatcherPriority.Background);
            CheckRigSource(pane.VerticalOffset > 0, "missing overflow " + pane.Name);
            CheckRigSource(from.MoveFocus(new TraversalRequest(direction)) && button.IsKeyboardFocusWithin,
                "Tab traversal to " + button.Name);
            await Dispatcher.Yield(DispatcherPriority.Background);
            Visible(button,pane);
            pane.ScrollToBottom();
            await Dispatcher.Yield(DispatcherPriority.Background);
            double y = button.TranslatePoint(new Point(),pane).Y;
            pane.ScrollToVerticalOffset(pane.VerticalOffset + y - (pane.ViewportHeight - button.ActualHeight)/2);
            await Dispatcher.Yield(DispatcherPriority.Background);
            Visible(button,pane);
        }
        Visible(editor.GroupParts,editor.BonePanel);
        Visible(editor.MorePose,editor.PoseScroll);
        await Reach(editor.BonePanel,editor.GroupParts,editor.FindBone,FocusNavigationDirection.Previous);
        ClickRigSource(editor.MorePose);
        await Dispatcher.Yield(DispatcherPriority.Background);
        await Reach(editor.PoseScroll,editor.MorePose,editor.KeyValue,FocusNavigationDirection.Next);
        ClickRigSource(editor.MorePose);
    }

    private static void CheckRigCompactSelection(RigWorkshop editor)
    {
        editor.UpdateLayout();
        var list = editor.Bones;
        var item = list.ItemContainerGenerator.ContainerFromIndex(list.SelectedIndex) as ListBoxItem ??
            throw new InvalidOperationException("Selected joint is outside the visible list");
        foreach (FrameworkElement pane in new FrameworkElement[] { list, editor.BonePanel })
        {
            double top = item.TranslatePoint(new Point(),pane).Y;
            CheckRigSource(top >= -1 && top + item.ActualHeight <= pane.ActualHeight + 1,
                $"joint {list.SelectedIndex} clipped by {pane.Name} ({top}+{item.ActualHeight} / {pane.ActualHeight})");
        }
        foreach (var box in new[] { editor.AxisX,editor.AxisY,editor.AxisZ })
        {
            if (box.IsKeyboardFocusWithin) continue;
            var summary = box.Template.FindName("Rounded",box) as TextBlock ??
                throw new InvalidOperationException("Missing compact axis label");
            double x = summary.TranslatePoint(new Point(),box).X;
            double right = summary.TranslatePoint(new Point(summary.ActualWidth,0),box).X;
            CheckRigSource(summary.IsVisible && summary.Text.Length > 0 && x >= 2 && right <= box.ActualWidth-2 &&
                string.Equals(box.Text,box.ToolTip as string,StringComparison.Ordinal),
                $"{box.Name} clipped or lost exact tooltip ({x} to {right} / {box.ActualWidth})");
        }
    }
}
