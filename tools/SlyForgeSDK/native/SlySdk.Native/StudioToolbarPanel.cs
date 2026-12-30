using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

/// <summary>
/// Keep the file, navigation, search and build groups intact. Measure their
/// actual captions so a translated command or shortcut can trigger a second row.
/// </summary>
public sealed class StudioToolbarPanel : Panel
{
    private const double Gap = 6;
    private const double RowGap = 4;
    private bool twoRows;

    protected override Size MeasureOverride(Size availableSize)
    {
        foreach (UIElement group in InternalChildren)
            group.Measure(new Size(availableSize.Width, double.PositiveInfinity));

        var files = InternalChildren[0].DesiredSize;
        var navigation = InternalChildren[1].DesiredSize;
        var search = InternalChildren[2].DesiredSize;
        var build = InternalChildren[3].DesiredSize;
        double full = files.Width + navigation.Width + search.Width + build.Width + 3 * Gap;
        twoRows = full > availableSize.Width;
        var first = Math.Max(navigation.Height, search.Height);
        var second = Math.Max(files.Height, build.Height);
        if (!twoRows) return new Size(full, Math.Max(first, second));

        // If a very small screen cannot fit two groups side by side, allow
        // the WrapPanel groups to flow without shrinking the search or file icons.
        InternalChildren[1].Measure(new Size(Math.Max(0, availableSize.Width - search.Width - Gap), double.PositiveInfinity));
        InternalChildren[3].Measure(new Size(Math.Max(0, availableSize.Width - files.Width - Gap), double.PositiveInfinity));
        first = Math.Max(InternalChildren[1].DesiredSize.Height, search.Height);
        second = Math.Max(files.Height, InternalChildren[3].DesiredSize.Height);
        return new Size(availableSize.Width, first + (second > 0 ? RowGap + second : 0));
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        var files = InternalChildren[0];
        var navigation = InternalChildren[1];
        var search = InternalChildren[2];
        var build = InternalChildren[3];
        double first = twoRows ? Math.Max(navigation.DesiredSize.Height, search.DesiredSize.Height) : finalSize.Height;
        double secondTop = twoRows ? first + RowGap : 0;
        double second = Math.Max(0, finalSize.Height - secondTop);
        double right = finalSize.Width - build.DesiredSize.Width;
        Place(files, 0, secondTop, second);
        Place(navigation, twoRows || files.DesiredSize.Width == 0 ? 0 : files.DesiredSize.Width + Gap, 0, first);
        Place(search, (twoRows || build.DesiredSize.Width == 0 ? finalSize.Width : right - Gap) - search.DesiredSize.Width, 0, first);
        Place(build, right, secondTop, second);
        return finalSize;

        static void Place(UIElement group, double x, double y, double height)
        {
            var size = group.DesiredSize;
            group.Arrange(new Rect(new Point(x, y + Math.Max(0, height - size.Height) * .5), size));
        }
    }
}
