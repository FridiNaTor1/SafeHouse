using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Threading;

namespace SlySdk.Native;

public sealed class RigAxisSummary : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
    {
        if (value is not string text || text.Length <= 7) return value;
        if (!float.TryParse(text.Trim().Replace(',','.'),NumberStyles.Float,CultureInfo.InvariantCulture,out var number)
            || !float.IsFinite(number)) return text;
        for (int digits = 5; digits >= 2; --digits)
        {
            var summary = number.ToString("G" + digits, CultureInfo.CurrentCulture);
            if (summary.Length <= 8) return summary;
        }
        return number.ToString("G2", CultureInfo.CurrentCulture);
    }

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}

public partial class RigWorkshop
{
    private bool revealingBone;
    private void BonePanelReady(object sender, RoutedEventArgs e) => RevealSelectedBone();
    private void BonePanelResized(object sender, SizeChangedEventArgs e) => RevealSelectedBone();

    // The list and the column can both scroll. Measure the selected row after the list
    // has realized its container. The pinned clip picker stays reachable at any offset.
    // ScrollViewer rounds positions to device pixels. Leave space around the
    // focused button at fractional DPI, even when arriving via Shift+Tab.
    private void RevealAction(Button button, ScrollViewer pane)
    {
        button.BringIntoView();
        Dispatcher.InvokeAsync(() =>
        {
            if (!IsVisible || !button.IsKeyboardFocusWithin || !button.IsVisible) return;
            var top = button.TranslatePoint(new Point(),pane).Y;
            var delta = top < 3 ? top - 3 : Math.Max(0,top + button.ActualHeight + 3 - pane.ViewportHeight);
            if (Math.Abs(delta) > .25) pane.ScrollToVerticalOffset(pane.VerticalOffset + delta);
        },DispatcherPriority.Loaded);
    }

    private void RevealSelectedBone()
    {
        if (revealingBone || !IsLoaded || Bones.SelectedIndex < 0) return;
        revealingBone = true;
        Dispatcher.InvokeAsync(() =>
        {
            revealingBone = false;
            if (!IsVisible || Bones.SelectedItem is not { } item || FindBone.IsKeyboardFocusWithin || GroupParts.IsKeyboardFocusWithin) return;
            Bones.ScrollIntoView(item);
            Bones.UpdateLayout();
            if (Bones.ItemContainerGenerator.ContainerFromItem(item) is not ListBoxItem row) return;
            var top = row.TranslatePoint(new Point(), BonePanel).Y;
            var bottom = top + row.ActualHeight;
            var delta = top < 2 ? top - 2 : Math.Max(0, bottom - BonePanel.ViewportHeight + 2);
            // A previous, smaller viewport can leave the button half above the scroll edge.
            if (compactPose && GroupParts.IsVisible && !ClipDetails.IsVisible)
            {
                double button = GroupParts.TranslatePoint(new Point(),BonePanel).Y;
                if (button < delta && bottom - button + 2 <= BonePanel.ViewportHeight) delta = button;
            }
            if (Math.Abs(delta) > .25) BonePanel.ScrollToVerticalOffset(BonePanel.VerticalOffset + delta);
        },DispatcherPriority.Loaded);
    }
}
