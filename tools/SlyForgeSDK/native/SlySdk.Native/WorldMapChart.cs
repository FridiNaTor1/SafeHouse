using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

// Plan view in metres. Only the screen transform inverts Y.
// The circles show activation distances, not the outline of native terrain.
public class WorldMapChart : FrameworkElement
{
    internal MapIsland[] Data { get; set; } = [];
    internal CultureInfo AxisCulture { get; set; } = CultureInfo.CurrentCulture;
    internal int Selected { get; set; }
    internal bool Editable { get; set; }
    internal Action<int>? Picked;
    internal Action<MapIsland>? Moved;
    private double scale = 0.1;
    private Point centre;
    private bool fitAll = true;
    private Point dragOrigin, originalCentre;
    private MapIsland? original;
    private bool draggingPort;
    private const double PortHalfSide = 4.5;
    private readonly Dictionary<int, Rect> labels = [];
    private static readonly Typeface LabelFont = new(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.SemiBold, FontStretches.Normal);
    private static readonly Typeface AxisFont = new("Consolas");
    private static SolidColorBrush ColorBrush(uint argb)
    {
        var brush = new SolidColorBrush(Color.FromArgb((byte)(argb >> 24), (byte)(argb >> 16), (byte)(argb >> 8), (byte)argb));
        brush.Freeze();
        return brush;
    }
    private static readonly Brush Sea = ColorBrush(0xff101f2c), Grid = ColorBrush(0xff203949),
        Axis = ColorBrush(0xff416172), Muted = ColorBrush(0xff98b6c8), Teal = ColorBrush(0xff7ee4df),
        Radius = ColorBrush(0x87549eaa), Water = ColorBrush(0x182b929e), Active = ColorBrush(0x2135b7b2),
        Island = ColorBrush(0xffb194ff), Port = ColorBrush(0xffffd587), Paper = ColorBrush(0xfff0f3ff),
        Plate = ColorBrush(0xf51b2c3c), Selection = ColorBrush(0xff493978);
    internal Point Pixel(double x, double y) => new(ActualWidth * 0.5 + (x - centre.X) * scale, ActualHeight * 0.5 - (y - centre.Y) * scale);
    internal Point Metres(Point p) => new(centre.X + (p.X - ActualWidth * 0.5) / scale, centre.Y - (p.Y - ActualHeight * 0.5) / scale);
    private Point Origin(MapIsland i) => Pixel(i.X, i.Y);
    private Point PortPoint(MapIsland i) => Pixel(i.PortX, i.PortY);
    internal virtual void Fit(int? index)
    {
        if (Data.Length == 0 || ActualWidth < 1 || ActualHeight < 1) return;
        MapIsland[] points = index is int n ? [Data[n]] : Data;
        double left = points.Min(i => Math.Min(i.X, i.PortX - i.Range));
        double right = points.Max(i => Math.Max(i.X, i.PortX + i.Range));
        double bottom = points.Min(i => Math.Min(i.Y, i.PortY - i.Range));
        double top = points.Max(i => Math.Max(i.Y, i.PortY + i.Range));
        FitBounds(left, right, bottom, top, index == null);
    }
    protected void FitBounds(double left, double right, double bottom, double top, bool all)
    {
        fitAll = all;
        centre = new((left + right) / 2, (bottom + top) / 2);
        scale = Math.Clamp(Math.Min(Math.Max(100, ActualWidth - 116) / Math.Max(1, right - left),
            Math.Max(100, ActualHeight - 108) / Math.Max(1, top - bottom)), 0.001, 4);
        InvalidateVisual();
    }
    internal void EnsureVisible(int n)
    {
        var frame = new Rect(RenderSize);
        frame.Inflate(-18, -18);
        if (!frame.Contains(Origin(Data[n])) || !frame.Contains(PortPoint(Data[n]))) Fit(null);
    }
    protected override void OnRenderSizeChanged(SizeChangedInfo info)
    {
        base.OnRenderSizeChanged(info);
        if (fitAll) Fit(null);
        else InvalidateVisual();
    }
    internal void Zoom(double factor, Point? at = null)
    {
        if (IsMouseCaptured) return;
        var pivot = at ?? new Point(ActualWidth / 2, ActualHeight / 2);
        var before = Metres(pivot);
        scale = Math.Clamp(scale * factor, 0.001, 4);
        centre += before - Metres(pivot);
        fitAll = false;
        InvalidateVisual();
    }
    protected override void OnMouseWheel(MouseWheelEventArgs e)
    {
        Zoom(e.Delta > 0 ? 1.24 : 1 / 1.24, e.GetPosition(this));
        e.Handled = true;
    }
    private (int Index, bool Port) Hit(Point p)
    {
        if (Selected < 0) return (-1, false); // Reference map in the patrol editor.
        int found = -1;
        double distance = double.MaxValue;
        bool port = false;
        // Hit-test in reverse painting order. Even when zoomed out, the visible
        // diamond moves only the port. The exposed ring and label move the pair.
        for (int layer = Data.Length; layer >= 0; --layer)
        {
            if (layer == Selected) continue;
            int k = layer == Data.Length ? Selected : layer;
            var i = Data[k];
            Vector delta = p - PortPoint(i);
            if (Math.Abs(delta.X) + Math.Abs(delta.Y) <= PortHalfSide * Math.Sqrt(2)) return (k, true);
            double a = (p - Origin(i)).Length;
            if (a <= (k == Selected ? 13 : 8)) return (k, false);
            double b = delta.Length;
            if (a <= 13 && a < distance) (found, distance, port) = (k, a, false);
            if (b <= 9 && b < distance) (found, distance, port) = (k, b, true);
        }
        if (found != -1) return (found, port);
        foreach (var (n, bounds) in labels)
            if (bounds.Contains(p)) return (n, false);
        return (-1, false);
    }
    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        if (IsMouseCaptured || Data.Length == 0) return;
        dragOrigin = e.GetPosition(this);
        originalCentre = centre;
        var (n, port) = Hit(dragOrigin);
        if (n >= 0)
        {
            if (!Editable) return;
            Picked?.Invoke(n);
            original = Data[n];
            draggingPort = port;
        }
        Focus();
        if (!CaptureMouse()) { original = null; return; }
        Cursor = Cursors.SizeAll;
        e.Handled = true;
    }
    protected override void OnMouseMove(MouseEventArgs e)
    {
        Point p = e.GetPosition(this);
        if (!IsMouseCaptured)
        {
            Cursor = Editable && Hit(p).Index >= 0 ? Cursors.Hand : Cursors.ScrollAll;
            return;
        }
        var delta = (p - dragOrigin) / scale;
        if (original is { } item)
        {
            int dx = (int)Math.Round(delta.X), dy = (int)Math.Round(-delta.Y);
            const int limit = WorldMap.Limit;
            var next = draggingPort ? item with
            {
                PortX = Math.Clamp(item.PortX + dx, -limit, limit),
                PortY = Math.Clamp(item.PortY + dy, -limit, limit)
            } : item.Move(dx, dy);
            if (next != Data[Selected]) Moved?.Invoke(next);
        }
        else centre = originalCentre + new Vector(-delta.X, delta.Y);
        fitAll = false;
        InvalidateVisual();
    }
    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        if (IsMouseCaptured) ReleaseMouseCapture();
    }
    protected override void OnLostMouseCapture(MouseEventArgs e)
    {
        original = null;
        Cursor = Cursors.Arrow;
        base.OnLostMouseCapture(e);
    }
    internal virtual bool CancelDrag()
    {
        if (!IsMouseCaptured) return false;
        if (original != null) Moved?.Invoke(original);
        centre = originalCentre;
        ReleaseMouseCapture();
        InvalidateVisual();
        return true;
    }
    private FormattedText Text(string text, double size, Brush color, bool axis = false) =>
        new(text, CultureInfo.InvariantCulture, FlowDirection.LeftToRight, axis ? AxisFont : LabelFont, size, color,
            VisualTreeHelper.GetDpi(this).PixelsPerDip);

    private void DrawGrid(DrawingContext dc, List<Rect> occupied)
    {
        double baseStep = Math.Pow(10, Math.Floor(Math.Log10(90 / scale)));
        double step = new[] { 1, 2, 5, 10 }.First(m => m * baseStep * scale >= 89.99) * baseStep;
        var topLeft = Metres(new Point(0, 0));
        var end = Metres(new Point(ActualWidth, ActualHeight));
        string Tick(double n) => n == 0 ? "0 m" : Math.Abs(n) >= 1000 ? (n / 1000).ToString("0.#", AxisCulture) + " km"
            : n.ToString("0", AxisCulture) + " m";
        void DrawTick(FormattedText text, Point p)
        {
            dc.DrawText(text, p);
            occupied.Add(new Rect(p.X, p.Y, text.Width, text.Height));
        }
        var line = new Pen(Grid, 1);
        var axis = new Pen(Axis, 1);
        for (double x = Math.Ceiling(topLeft.X / step) * step; x <= end.X; x += step)
        {
            double px = Pixel(x, 0).X;
            dc.DrawLine(x == 0 ? axis : line, new Point(px, 0), new Point(px, ActualHeight));
            var text = Text(Tick(x), 11, Muted, true);
            if (px > 58 && px + text.Width + 6 < ActualWidth)
                DrawTick(text, new Point(px + 4, ActualHeight - 19));
        }
        for (double y = Math.Ceiling(end.Y / step) * step; y <= topLeft.Y; y += step)
        {
            double py = Pixel(0, y).Y;
            dc.DrawLine(y == 0 ? axis : line, new Point(0, py), new Point(ActualWidth, py));
            if (py > 20 && py < ActualHeight - 26)
                DrawTick(Text(Tick(y), 11, Muted, true), new Point(6, py - 15));
        }
        Point north = new(ActualWidth - 24, 29);
        occupied.Add(new Rect(north.X - 7, north.Y - 22, 14, 40));
        dc.DrawText(Text("N", 12, Paper), north + new Vector(-5, -22));
        dc.DrawLine(new Pen(Paper, 1.5), north, north + new Vector(0, 16));
        dc.DrawLine(new Pen(Paper, 1.5), north, north + new Vector(-5, 9));
        dc.DrawLine(new Pen(Paper, 1.5), north, north + new Vector(5, 9));
    }
    protected virtual void DrawMapLayer(DrawingContext dc, List<Rect> occupied) { }
    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        dc.DrawRectangle(Sea, null, new Rect(RenderSize));
        if (ActualWidth < 80 || ActualHeight < 80 || Data.Length == 0) return;
        List<Rect> occupied = [];
        DrawGrid(dc, occupied);
        labels.Clear();
        var order = Enumerable.Range(0, Data.Length).OrderBy(n => n == Selected).ToArray();
        foreach (var n in order)
        {
            var i = Data[n];
            double radius = i.Range * scale;
            var edge = new Pen(n == Selected ? Teal : Radius, n == Selected ? 1.6 : 1) { DashStyle = DashStyles.Dash };
            dc.DrawEllipse(n == Selected ? Active : Water, edge, PortPoint(i), radius, radius);
            dc.DrawLine(new Pen(n == Selected ? Port : Muted, 1.2), Origin(i), PortPoint(i));
        }
        DrawMapLayer(dc, occupied);
        foreach (var n in order)
        {
            var island = Origin(Data[n]);
            var port = PortPoint(Data[n]);
            bool selected = n == Selected;
            if (selected) dc.DrawEllipse(Selection, new Pen(Island, 1.5), island, 13, 13);
            dc.DrawEllipse(selected ? Island : Plate, new Pen(selected ? Paper : Island, 2), island, 7, 7);
            dc.PushTransform(new RotateTransform(45, port.X, port.Y));
            dc.DrawRectangle(Port, new Pen(Sea, 1.3),
                new Rect(port.X - PortHalfSide, port.Y - PortHalfSide, 2 * PortHalfSide, 2 * PortHalfSide));
            dc.Pop();
            double gap = selected ? 14 : 10;
            foreach (var p in new[] { island, port }) occupied.Add(new Rect(p.X - gap, p.Y - gap, gap * 2, gap * 2));
        }
        foreach (int n in order.Reverse())
        {
            Point pin = Origin(Data[n]);
            if (pin.X < 0 || pin.Y < 0 || pin.X > ActualWidth || pin.Y > ActualHeight) continue;
            var label = Text(Data[n].Name, 13, Paper);
            if (label.Width > ActualWidth - 30) label.MaxTextWidth = ActualWidth - 30;
            double w = label.Width + 16, h = label.Height + 7;
            Rect Best(double x, double y) => new(Math.Clamp(x, 4, Math.Max(4, ActualWidth - w - 4)),
                Math.Clamp(y, 4, Math.Max(4, ActualHeight - h - 4)), w, h);
            double mid = pin.X - w / 2;
            var candidates = new List<Rect> { Best(mid, pin.Y - h - 18), Best(mid, pin.Y + 18),
                Best(pin.X + 18, pin.Y - h / 2), Best(pin.X - w - 18, pin.Y - h / 2),
                Best(pin.X + 18, pin.Y + 18), Best(pin.X - w - 18, pin.Y + 18),
                Best(pin.X + 18, pin.Y - h - 18), Best(pin.X - w - 18, pin.Y - h - 18) };
            for (int k = 1; k <= 5; k++)
            {
                candidates.Add(Best(mid, pin.Y - h - 18 - k * (h + 4)));
                candidates.Add(Best(mid, pin.Y + 18 + k * (h + 4)));
            }
            var box = candidates.FirstOrDefault(b => !occupied.Any(a => a.IntersectsWith(b)));
            if (box.Width == 0) continue;
            labels.Add(n, box);
            occupied.Add(box);
            var nearest = new Point(Math.Clamp(pin.X, box.Left, box.Right), Math.Clamp(pin.Y, box.Top, box.Bottom));
            if ((nearest - pin).Length > 20)
                dc.DrawLine(new Pen(Muted, 1), pin + (nearest - pin) * (14 / (nearest - pin).Length), nearest);
            dc.DrawRoundedRectangle(n == Selected ? Selection : Plate, new Pen(n == Selected ? Island : Axis, 1), box, 5, 5);
            dc.DrawText(label, new Point(box.X + 8, box.Y + 3));
        }
    }
}
