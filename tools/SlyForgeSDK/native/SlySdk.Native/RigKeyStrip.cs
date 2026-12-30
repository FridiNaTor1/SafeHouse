using System.Globalization;
using System.Windows;
using System.Windows.Media;

namespace SlySdk.Native;

// Draw directly instead of adding a control per key. A single clip can contain many thousands.
public sealed class RigKeyStrip : FrameworkElement
{
    private static readonly Brush Panel = new SolidColorBrush(Color.FromRgb(20, 21, 31));
    private static readonly Pen GridLine = new(new SolidColorBrush(Color.FromRgb(53, 56, 76)), 1);
    private static readonly Pen CursorLine = new(Brushes.Turquoise, 1.5);
    private static readonly Brush KeyFill = new SolidColorBrush(Color.FromRgb(177, 154, 246));
    private static readonly Geometry Diamond = Geometry.Parse("M0 -5 L5 0 0 5 -5 0 Z");
    private const double PaddingX = 12;
    internal double[] Keys { get; set; } = [];
    internal int Selected { get; set; } = -1;
    internal double Duration { get; set; } = 1;
    internal double Playhead { get; set; }
    internal double? DragTime { get; set; }
    private double Span => Math.Max(1, ActualWidth - PaddingX * 2);
    private double X(double time) => PaddingX + Span * (time / Duration);
    internal double TimeAt(double x) => Math.Clamp((x - PaddingX) / Span, 0, 1) * Duration;

    internal int HitKey(Point position)
    {
        if (Keys.Length == 0 || Math.Abs(position.Y - 32) > 10) return -1;
        var index = Array.BinarySearch(Keys, TimeAt(position.X));
        if (index < 0)
        {
            index = ~index;
            if (index == Keys.Length || (index > 0 && position.X - X(Keys[index - 1]) < X(Keys[index]) - position.X)) index--;
        }
        return Math.Abs(X(Keys[index]) - position.X) <= 6 ? index : -1;
    }

    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        dc.DrawRectangle(Panel, null, new Rect(RenderSize));
        if (Duration <= 0 || ActualWidth < 70) return;
        var divisions = Math.Clamp((int)(Span / 88), 1, 24);
        for (int i = 0; i <= divisions; i++)
        {
            var time = Duration * i / divisions;
            var x = X(time);
            dc.DrawLine(GridLine, new Point(x, 19), new Point(x, ActualHeight));
            var text = new FormattedText($"{time:0.###} s", CultureInfo.CurrentCulture, FlowDirection.LeftToRight,
                new Typeface("Consolas"), 11, Brushes.LightSteelBlue, VisualTreeHelper.GetDpi(this).PixelsPerDip);
            dc.DrawText(text, new Point(Math.Clamp(x - text.Width / 2, 0, Math.Max(0, ActualWidth - text.Width)), 1));
        }
        dc.DrawLine(GridLine, new Point(0, 32), new Point(ActualWidth, 32));
        var last = -10d;
        for (int i = 0; i < Keys.Length; ++i)
        {
            var x = X(Keys[i]);
            if (i == Selected || x - last < 2) continue;
            DrawKey(x, KeyFill);
            last = x;
        }
        if (Selected >= 0 && Selected < Keys.Length) DrawKey(X(DragTime ?? Keys[Selected]), Brushes.Gold);
        var play = X(DragTime ?? Playhead);
        dc.DrawLine(CursorLine, new Point(play, 17), new Point(play, ActualHeight));
        dc.DrawLine(CursorLine, new Point(play - 4, 17), new Point(play + 4, 17));
        if (IsKeyboardFocused) dc.DrawLine(CursorLine, new Point(0, ActualHeight - 1), new Point(ActualWidth, ActualHeight - 1));

        void DrawKey(double x, Brush brush)
        {
            dc.PushTransform(new TranslateTransform(x, 32));
            dc.DrawGeometry(brush, null, Diamond);
            dc.Pop();
        }
    }
}
