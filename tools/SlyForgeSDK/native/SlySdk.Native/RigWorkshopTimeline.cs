using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

// Three synchronized tracks with a single time ruler. Only the visible pixels of each track are drawn.
public sealed class RigWorkshopTimeline : FrameworkElement
{
    internal string[] Labels = ["X", "Y", "Z"];
    internal GltfAnimation.Channel?[] Tracks = [null, null, null];
    internal double Duration = 1, Seconds;
    internal int Fps = 30;
    internal double KeyRadius;
    internal PathKind Selected;
    internal bool Snap;
    internal event Action<PathKind, double>? Seek;
    internal event Action? Insert;
    internal event Action? ViewChanged;
    internal event Action<PathKind, int, float>? Retime;
    internal double Zoom { get; private set; } = 1;
    internal double Start { get; private set; }
    internal double Visible => Duration / Zoom;
    private const int Left = 120, Top = 23;
    private double Row => (ActualHeight-Top)/3;
    private static readonly Brush Base = Brush(15,21,35), Highlight = Brush(48,53,99), Violet = Brush(179,185,255), Gold = Brush(255,209,119);
    private static readonly Pen Minor = new(Brush(62,71,98),1), Fine = new(Brush(43,50,73),.75), CursorPen = new(Gold,1.5);
    private static readonly Brush Influence = new SolidColorBrush(Color.FromArgb(60,255,194,80));
    private static readonly Geometry KeyShape = Geometry.Parse("M0 -5 L5 0 0 5 -5 0 Z");
    private (PathKind Path, int Key, double Start, GltfAnimation.Channel? Source)? drag;
    private double? destination;
    private double Span => Math.Max(1, ActualWidth - Left - 15);
    private static Brush Brush(byte r, byte g, byte b) => new SolidColorBrush(Color.FromRgb(r,g,b));
    private double X(double time) => Left + Span * (time-Start) / Visible;
    private double Fraction(double x) => Math.Clamp((x-Left) / Span,0,1);
    private double Time(double x)
    {
        var time = Math.Clamp(Start + Fraction(x) * Visible,0,Duration);
        return Snap && time != Duration ? Math.Min(Duration, Math.Round(time * Fps)/Fps) : time;
    }

    internal void Pan(double target)
    {
        Start = Math.Clamp(target,0,Duration-Visible);
        InvalidateVisual();
        ViewChanged?.Invoke();
    }

    internal void ZoomTo(double level, double? anchor = null)
    {
        double center = anchor ?? Seconds;
        var fraction = Math.Clamp((center-Start)/Visible,0,1);
        Zoom = Math.Clamp(level,1,256);
        Pan(center-Visible*fraction);
    }

    internal void Reveal()
    {
        if (Seconds < Start || Seconds > Start+Visible) Pan(Seconds-Visible*.34);
    }

    protected override void OnMouseWheel(MouseWheelEventArgs e)
    {
        if (Keyboard.Modifiers.HasFlag(ModifierKeys.Shift)) Pan(Start-Math.Sign(e.Delta)*Visible*.2);
        else ZoomTo(Zoom*(e.Delta > 0 ? 2 : .5),Start+Fraction(e.GetPosition(this).X)*Visible);
        e.Handled = true;
    }

    protected override void OnRender(DrawingContext dc)
    {
        if (Duration <= 0 || ActualWidth < Left+50 || ActualHeight <= Top) return;
        dc.DrawRectangle(Base, null, new Rect(RenderSize));
        dc.DrawRectangle(Highlight, null, new Rect(0, Top+(int)Selected*Row, ActualWidth, Row));
        dc.DrawRectangle(Gold,null,new Rect(0,Top+(int)Selected*Row,3,Row));
        if (KeyRadius > 0)
        {
            var first = Math.Max(Left,X(Math.Max(0,Seconds-KeyRadius)));
            var last = Math.Min(Left+Span,X(Math.Min(Duration,Seconds+KeyRadius)));
            if (last > first)
                dc.DrawRectangle(Influence,null,new Rect(first,Top+(int)Selected*Row,last-first,Row));
        }
        var dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;
        void Text(string value, double x, double y, Brush brush)
        {
            var text = new FormattedText(value, CultureInfo.CurrentCulture, FlowDirection.LeftToRight,
                new Typeface("Segoe UI"),12,brush,dpi);
            dc.DrawText(text, new Point(Math.Min(x,ActualWidth-text.Width-2), y));
        }
        Text($"F {Math.Round((destination ?? Seconds)*Fps):0}",8,2,Gold);
        // Restrict both ticks and key drawing to the visible window, even on a dense imported clip.
        var minimum = Visible / Math.Clamp((int)(Span / 96),1,48);
        var unit = Math.Pow(10, Math.Floor(Math.Log10(minimum)));
        var step = unit * new[] { 1, 2, 2.5, 5, 10 }.FirstOrDefault(n => n * unit >= minimum,10);
        var right = Start+Visible;
        if (Span/(Visible*Fps) >= 9)
        {
            for (double frame = Math.Ceiling(Start*Fps); frame <= right*Fps; frame++)
            {
                var x = X(frame/Fps);
                dc.DrawLine(Fine,new(x,Top),new(x,ActualHeight));
            }
        }
        for (var tick = Math.Ceiling(Start/step); tick*step < right; tick++)
        {
            double t = tick*step;
            if (X(right)-X(t) < 80) break;
            Tick(t);
        }
        Tick(right);
        void Tick(double value)
        {
            double x = X(value);
            dc.DrawLine(Minor,new(x,Top),new(x,ActualHeight));
            Text($"{value:0.#####} s",x-8,2,Brushes.LightSteelBlue);
        }
        for (int i = 0; i < 3; i++)
        {
            double mid = Top+i*Row + Row*.5;
            var times = Tracks[i]?.Times;
            Text(Labels[i], 8,mid-8,i==(int)Selected ? Gold : Brushes.LightSteelBlue);
            Text(times?.Length.ToString() ?? "–", 75,mid-8,Violet);
            dc.DrawLine(Minor,new(Left,mid),new(Left+Span,mid));
            if (times is null) continue;
            var first = Array.BinarySearch(times,Start);
            var last = -3d;
            for (int key = first < 0 ? ~first : first; key < times.Length && times[key] <= right; key++)
            {
                bool active = i == (int)Selected && times[key] == (float)Seconds;
                double x = X(active && destination != null ? destination.Value : times[key]);
                if (!active && x-last < 3) continue;
                dc.PushTransform(new TranslateTransform(x,mid));
                dc.DrawGeometry(active ? Gold : Violet,null,KeyShape);
                dc.Pop();
                if (!active) last = x;
            }
        }
        var play = X(destination ?? Seconds);
        if (play < Left || play > Left+Span) return;
        dc.DrawLine(CursorPen,new(play,18),new(play,ActualHeight));
        dc.DrawLine(CursorPen,new(play-4,18),new(play+4,18));
    }

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        Focus();
        var pt = e.GetPosition(this);
        var path = pt.Y < Top ? Selected : (PathKind)Math.Clamp((int)((pt.Y - Top)/Row),0,2);
        int hit = -1;
        double time = pt.X < Left-8 ? Seconds : Time(pt.X);
        if (pt.Y >= Top && Tracks[(int)path]?.Times is { } keys)
        {
            double threshold = 7;
            var first = Array.BinarySearch(keys,Start+Fraction(pt.X)*Visible);
            if (first < 0) first = ~first;
            for (int i = Math.Max(first-1,0); i <= first && i < keys.Length; i++)
            {
                var distance = Math.Abs(pt.X - X(keys[i]));
                if (keys[i] >= Start && keys[i] <= Start+Visible && distance < threshold)
                { threshold = distance; hit=i; time=keys[i]; }
            }
        }
        Seek?.Invoke(path, time);
        e.Handled = true;
        if (pt.X < Left-8 || Selected != path || (float)Seconds != (float)time) return;
        if (e.ClickCount == 2 && pt.Y >= Top)
        {
            if (hit == -1) Insert?.Invoke();
            return;
        }
        // Seeking may auto-key an earlier edit and shift the key index.
        if (hit >= 0 && Tracks[(int)path] is { } updated) hit = Array.BinarySearch(updated.Times,time);
        if (CaptureMouse()) drag = (path,hit,pt.X,Tracks[(int)path]);
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        if (drag is not { } target || !IsMouseCaptured) return;
        double x = e.GetPosition(this).X;
        if (target.Key < 0) Seek?.Invoke(target.Path,Time(x));
        else if (Math.Abs(x-target.Start) >= 3 || destination.HasValue)
        {
            destination = Time(x);
            InvalidateVisual();
        }
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        var target = drag;
        var time = destination;
        ReleaseMouseCapture();
        if (target is { Key: >= 0 } key && time.HasValue)
            CompleteRetime(key.Path,key.Key,key.Source,(float)time.Value);
    }

    internal void CompleteRetime(PathKind path,int key,GltfAnimation.Channel? source,float at)
    {
        // Undo or Delete may have replaced the channel while the pointer was captured.
        if (at != (float)Seconds && source != null && ReferenceEquals(source,Tracks[(int)path]))
            Retime?.Invoke(path,key,at);
    }

    protected override void OnLostMouseCapture(MouseEventArgs e)
    {
        drag=null;
        destination=null;
        InvalidateVisual();
    }
}
