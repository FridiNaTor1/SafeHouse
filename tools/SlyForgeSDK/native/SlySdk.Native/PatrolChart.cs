using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

// Reuse the island editor's world transform, north-up grid, zoom and pan.
// Island and harbour markers are reference points here, never drag targets.
public sealed class PatrolChart : WorldMapChart
{
    internal PatrolLoop[] Routes { get; set; } = [];
    internal int Route { get; set; }
    internal int Waypoint { get; set; }
    internal Action<int, int>? Pick;
    internal Action<PatrolPoint?>? Preview;
    internal Action<PatrolPoint>? Commit;
    private PatrolPoint? moving;
    private const double FocusRadius = 11;
    private Vector offset;
    private static readonly Brush Lane = new SolidColorBrush(Color.FromRgb(103, 168, 183)),
        Current = new SolidColorBrush(Color.FromRgb(101, 238, 215)),
        PointFill = new SolidColorBrush(Color.FromRgb(18, 30, 45)),
        Highlight = new SolidColorBrush(Color.FromRgb(255, 207, 117));

    public PatrolChart() => Selected = -1;

    internal override void Fit(int? index)
    {
        if (Routes.Length == 0 || ActualWidth < 1 || ActualHeight < 1) return;
        var points = index is int n ? Routes[n].Points : Routes.SelectMany(r => r.Points)
            .Concat(Data.SelectMany(i => new PatrolPoint[] { new(i.X, i.Y), new(i.PortX, i.PortY) })).ToArray();
        FitBounds(points.Min(p => p.X), points.Max(p => p.X), points.Min(p => p.Y), points.Max(p => p.Y), index == null);
    }

    internal void RevealPoint()
    {
        var visible = new Rect(RenderSize);
        visible.Inflate(-16, -16);
        if (!visible.Contains(Position(Route, Waypoint))) Fit(Route);
    }

    private Point Position(int r, int i)
    {
        var p = r == Route && i == Waypoint && moving.HasValue ? moving.Value : Routes[r].Points[i];
        return Pixel(p.X, p.Y);
    }

    protected override void DrawMapLayer(DrawingContext dc, List<Rect> occupied)
    {
        if (Routes.Length == 0) return;
        // Put muted lines behind the labels. Reserve the active polyline so
        // its arrows and drag handles remain visible over the reference map.
        var background = new Pen(Lane, 1.5);
        for (int r = 0; r < Routes.Length; r++)
        {
            if (r == Route) continue;
            for (int i = 0; i < Routes[r].Points.Length; i++)
                dc.DrawLine(background, Position(r, i), Position(r, (i + 1) % Routes[r].Points.Length));
        }
        for (int i = 0; i < Routes[Route].Points.Length; i++)
        {
            var p = Position(Route, i);
            var delta = Position(Route, (i + 1) % Routes[Route].Points.Length) - p;
            int samples = Math.Clamp((int)Math.Ceiling(delta.Length / 14), 1, 128);
            for (int j = 0; j < samples; j++)
            {
                var at = p + delta * ((double)j / samples);
                occupied.Add(new Rect(at.X - 12, at.Y - 12, 24, 24));
            }
        }
    }

    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        if (Routes.Length == 0 || ActualWidth < 80 || ActualHeight < 80) return;
        var foreground = new Pen(Current, 2.5);
        var shadow = new Pen(PointFill, 5);
        var edge = new Pen(Current, 1.6);
        int count = Routes[Route].Points.Length;
        for (int i = 0; i < count; i++)
        {
            Point p = Position(Route, i), q = Position(Route, (i + 1) % count);
            dc.DrawLine(shadow, p, q);
            dc.DrawLine(foreground, p, q);
            if ((q - p).Length < 46) continue;
            var unit = (q - p) / (q - p).Length;
            var tip = p + (q - p) * 0.5 + unit * 3;
            var side = new Vector(-unit.Y, unit.X) * 4;
            dc.DrawLine(foreground, tip, tip - unit * 7 + side);
            dc.DrawLine(foreground, tip, tip - unit * 7 - side);
        }
        for (int i = 0; i < count; i++)
            if (i != Waypoint) dc.DrawEllipse(PointFill, edge, Position(Route, i), 4, 4);
        var focus = Position(Route, Waypoint);
        dc.DrawEllipse(Highlight, new Pen(PointFill, 2), focus, FocusRadius, FocusRadius);
        var number = new FormattedText((Waypoint + 1).ToString(CultureInfo.InvariantCulture), CultureInfo.InvariantCulture,
            FlowDirection.LeftToRight, new Typeface("Segoe UI Semibold"), 11, PointFill, VisualTreeHelper.GetDpi(this).PixelsPerDip);
        dc.DrawText(number, new Point(focus.X - number.Width / 2, focus.Y - number.Height / 2));
    }

    internal (int Route, int Index, bool Handle) PickAt(Point mouse)
    {
        // The numbered handle is drawn last and may cover adjacent nodes at low zoom.
        if ((mouse - Position(Route, Waypoint)).Length <= FocusRadius)
            return (Route, Waypoint, true);
        // Prefer visible handles and otherwise allow selecting any route by its line.
        double nearest = 10;
        int found = -1;
        for (int i = 0; i < Routes[Route].Points.Length; i++)
        {
            double d = (mouse - Position(Route, i)).Length;
            if (d < nearest) (found, nearest) = (i, d);
        }
        if (found >= 0) return (Route, found, true);
        int route = -1;
        nearest = 7;
        for (int r = 0; r < Routes.Length; r++)
        {
            for (int i = 0; i < Routes[r].Points.Length; i++)
            {
                int j = (i + 1) % Routes[r].Points.Length;
                Point a = Position(r, i), b = Position(r, j);
                Vector ab = b - a;
                double t = Math.Clamp(Vector.Multiply(mouse - a, ab) / Math.Max(ab.LengthSquared, 1e-10), 0, 1);
                double d = (mouse - (a + ab * t)).Length;
                if (d < nearest) (route, found, nearest) = (r, t <= 0.5 ? i : j, d);
            }
        }
        return (route, found, false);
    }

    internal PatrolPoint PointAt(Point screen)
    {
        var m = Metres(screen) + offset;
        static int Value(double n) => (int)Math.Clamp(Math.Round(n), -PatrolRoutes.Limit, PatrolRoutes.Limit);
        return new(Value(m.X), Value(m.Y));
    }

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        if (!Editable || IsMouseCaptured || Routes.Length == 0) return;
        var p = e.GetPosition(this);
        var hit = PickAt(p);
        if (hit.Route < 0) { base.OnMouseLeftButtonDown(e); return; }
        Focus();
        Pick?.Invoke(hit.Route, hit.Index);
        if (e.ClickCount == 2) Fit(Route);
        else if (hit.Handle && CaptureMouse())
        {
            var original = Routes[Route].Points[Waypoint];
            offset = new Point(original.X, original.Y) - Metres(p);
            moving = original;
            Cursor = Cursors.SizeAll;
        }
        e.Handled = true;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        if (!IsMouseCaptured || moving == null)
        {
            base.OnMouseMove(e);
            if (!IsMouseCaptured && Editable && Routes.Length > 0 && PickAt(e.GetPosition(this)).Route >= 0)
                Cursor = Cursors.Hand;
            return;
        }
        var p = PointAt(e.GetPosition(this));
        if (p == moving) return;
        moving = p;
        Preview?.Invoke(p);
        InvalidateVisual();
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        if (moving == null) { base.OnMouseLeftButtonUp(e); return; }
        var p = PointAt(e.GetPosition(this));
        moving = null;
        ReleaseMouseCapture();
        Commit?.Invoke(p);
        e.Handled = true;
    }

    protected override void OnLostMouseCapture(MouseEventArgs e)
    {
        if (moving.HasValue)
        {
            moving = null;
            Preview?.Invoke(null);
        }
        offset = default;
        base.OnLostMouseCapture(e);
        InvalidateVisual();
    }

    internal override bool CancelDrag()
    {
        if (moving == null) return base.CancelDrag();
        ReleaseMouseCapture();
        return true;
    }
}
