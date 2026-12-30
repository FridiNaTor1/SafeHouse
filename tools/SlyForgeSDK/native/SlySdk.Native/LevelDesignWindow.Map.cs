using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;

namespace SlySdk.Native;

internal sealed partial class LevelDesignWindow
{
    private const double CellWidth = 12;
    private const int Size = LevelDesign.Size;
    private readonly Ellipse brushPreview = new() {
        Stroke = Brushes.White, StrokeThickness = 1.5, Visibility = Visibility.Hidden,
        IsHitTestVisible = false, Fill = new SolidColorBrush(Color.FromArgb(36,255,255,255))
    };
    private byte[]? stroke;
    private LevelCell previous;
    private readonly HashSet<LevelCell> touched = [];

    private LevelCell Hit(MouseEventArgs e)
    {
        var p = e.GetPosition(board);
        return new((int)Math.Floor(p.X/CellWidth),(int)Math.Floor(p.Y/CellWidth));
    }

    private void BoardDown(object sender, MouseButtonEventArgs e)
    {
        var p = Hit(e);
        if ((uint)p.X >= Size || (uint)p.Y >= Size || e.ChangedButton is not (MouseButton.Left or MouseButton.Right)) return;
        e.Handled = true;
        EndStroke();
        board.Focus();
        BeginCell(p,e.ChangedButton == MouseButton.Right);
        if (stroke != null && !board.CaptureMouse()) EndStroke();
    }

    private void BeginCell(LevelCell p, bool right)
    {
        if (right || NpcMode) { ClickNpcCell(p.X,p.Y,right); return; }
        if (TrySelectNpc(p.X,p.Y)) return;
        if (tool == Tool.Crate) { PlaceCrate(p.X,p.Y); return; }
        if (tool == Tool.Spawn)
        {
            if (!design.IsLand(p.X,p.Y) || design.Npcs.Any(n => n.X == p.X && n.Y == p.Y))
            {
                Status(T("Kies een vrij stuk land.","Choose an unoccupied land tile."));
                return;
            }
            Change(() => design.Spawn = p);
            Status(T("Startpunt verplaatst.","Spawn moved."));
            return;
        }
        stroke = design.Encode();
        shape = (StrokeKind)BrushShape.SelectedIndex;
        previous = p;
        touched.Clear();
        Status(tool == Tool.Land ? T("Land tekenen…","Drawing land…") : T("Gummen…","Erasing…"));
        ContinueStroke(p);
    }

    private void PlaceCrate(int x,int y)
    {
        var p = new LevelCell(x,y);
        if (!design.IsLand(x,y) || design.Spawn == p || design.Npcs.Any(n => !LevelNpcPaths.CanWalk(design,n,p)))
        {
            Status(T("Kies vrij land buiten het startpunt en de routes.","Choose land away from the spawn point and routes."));
            return;
        }
        Change(() => design.Paint(p,'X'));
        Status(T("Kist geplaatst.","Crate placed."));
    }

    private void BoardMove(object sender, MouseEventArgs e)
    {
        var p = Hit(e);
        if ((uint)p.X >= Size || (uint)p.Y >= Size) return;
        CursorCell.Text = $"{p.X}, {p.Y}";
        if (stroke != null)
        {
            if (e.LeftButton != MouseButtonState.Pressed) EndStroke();
            else if (p != previous) ContinueStroke(p);
        }
        if (NpcMode) { PreviewNpcCell(p); return; }
        var radius = tool is Tool.Land or Tool.Erase && BrushShape.SelectedIndex != (int)StrokeKind.Rectangle
            ? (int)BrushRadius.Value : 0;
        brushPreview.Width = brushPreview.Height = CellWidth*(2*radius+1);
        Canvas.SetLeft(brushPreview,(p.X-radius)*CellWidth);
        Canvas.SetTop(brushPreview,(p.Y-radius)*CellWidth);
        brushPreview.Visibility = Visibility.Visible;
    }

    private void ContinueStroke(LevelCell to,bool finish = false)
    {
        if (stroke == null) return;
        if (shape != StrokeKind.Free && !finish) { PreviewStroke(to); return; }
        int radius = (int)BrushRadius.Value;
        bool dirty = false;
        int dx = to.X - previous.X, dy = to.Y - previous.Y;
        int length = Math.Max(1,Math.Max(Math.Abs(dx),Math.Abs(dy)));
        // Sample along the whole cursor path, so fast drags do not leave gaps.
        if (shape == StrokeKind.Rectangle)
        {
            Paint(previous);
            for (int y=Math.Min(previous.Y,to.Y); y<=Math.Max(previous.Y,to.Y); y++)
            for (int x=Math.Min(previous.X,to.X); x<=Math.Max(previous.X,to.X); x++)
                Paint(new(x,y));
        }
        else for (int step=finish ? 0 : 1; step<=length; step++)
        {
            var centre = new LevelCell(previous.X+(int)Math.Round((double)dx*step/length),
                previous.Y+(int)Math.Round((double)dy*step/length));
            Paint(centre);
            for (int y=-radius; y<=radius; y++)
            for (int x=-radius; x<=radius; x++)
                if (x*x+y*y <= (radius+.25)*(radius+.25)) Paint(new(centre.X+x,centre.Y+y));
        }
        previous = to;
        if (dirty && !finish) DrawMap();

        void Paint(LevelCell p)
        {
            if ((uint)p.X >= Size || (uint)p.Y >= Size || !touched.Add(p)) return;
            var old = design.Land[p.Y][p.X];
            if (tool == Tool.Land && old == '.') dirty |= design.Paint(p,'#');
            else if (tool == Tool.Erase && old != '.')
            {
                if (design.Paint(p,old == 'X' ? '#' : '.')) dirty = true;
                else Status(T("Startpunten en routes blijven beschermd.","Spawn points and routes stay protected."));
            }
        }
    }

    private void EndStroke()
    {
        if (stroke == null) return;
        var before = stroke;
        if (shape != StrokeKind.Free)
        {
            shapePreview = null;
            Status(T("Ctrl+Z maakt de hele vorm ongedaan.","Ctrl+Z undoes the entire shape."));
            ContinueStroke(shapeEnd,true);
        }
        stroke = null;
        if (board.IsMouseCaptured) board.ReleaseMouseCapture();
        Remember(before);
        if (Footnote.Text.EndsWith('…')) Status(T("Ctrl+Z maakt de hele streek ongedaan.","Ctrl+Z undoes the entire stroke."));
    }

    private static SolidColorBrush Tone(string hex) => new((Color)ColorConverter.ConvertFromString(hex));

    internal static DrawingBrush TerrainBrush(LevelDesign design, bool grid, int[]? reach = null,byte[]? profile = null)
    {
        const double cell = CellWidth, side = Size*cell;
        var map = new DrawingGroup();
        using (var dc = map.Open())
        {
            bool water = LevelAtmosphere.IsWater(design,profile);
            var background = new LinearGradientBrush(water ? Color.FromRgb(32,107,139) : Color.FromRgb(40,43,59),
                water ? Color.FromRgb(14,53,88) : Color.FromRgb(24,27,40),90);
            if (water && profile != null) background=AtmosphereSample.Sea(System.Text.Json.Nodes.JsonNode.Parse(profile)!.AsObject());
            dc.DrawRectangle(background,null,new Rect(0,0,side,side));
            if (water)
            {
                var ripple = new Pen(Tone("#426EE1EC"),1.8);
                for (int y=1; y<Size; y+=4)
                for (int x=1+(y%8); x<Size-1; x+=8)
                {
                    double u = x*cell, v = y*cell+5;
                    dc.DrawLine(ripple,new(u,v),new(u+16,v));
                    dc.DrawLine(ripple,new(u+8,v+4),new(u+25,v+4));
                }
            }
            var turf = Tone("#5B977A");
            var isolated = Tone("#AB624E");
            var edge = new Pen(Tone(water ? "#F6D398" : "#ADDFB6"),2);
            var wood = Tone("#A66231");
            var rim = new Pen(Tone("#4B2726"),1.5);
            var slat = new Pen(Tone("#FFDD92"),1.8);
            for (int y=0; y<Size; y++)
            for (int x=0; x<Size; x++)
            {
                if (!Ground(x,y)) continue;
                double u=x*cell, v=y*cell;
                dc.DrawRectangle(reach?[y*Size+x] == -1 ? isolated : turf,null,new Rect(u,v,cell+.25,cell+.25));
                if (!Ground(x,y-1)) dc.DrawLine(edge,new(u,v+1),new(u+cell,v+1));
                if (!Ground(x,y+1)) dc.DrawLine(edge,new(u,v+cell-1),new(u+cell,v+cell-1));
                if (!Ground(x-1,y)) dc.DrawLine(edge,new(u+1,v),new(u+1,v+cell));
                if (!Ground(x+1,y)) dc.DrawLine(edge,new(u+cell-1,v),new(u+cell-1,v+cell));
                if (design.Land[y][x] == 'X')
                {
                    dc.DrawRectangle(wood,rim,new Rect(u+.5,v+.5,cell-1,cell-1));
                    dc.DrawLine(slat,new(u+2,v+2),new(u+cell-2,v+cell-2));
                    dc.DrawLine(slat,new(u+2,v+cell-2),new(u+cell-2,v+2));
                }
            }
            if (grid)
            {
                var minor = new Pen(Tone("#26C5E5FF"),.8);
                var major = new Pen(Tone("#57C5E5FF"),1.1);
                for (int i=0; i<=Size; i++)
                {
                    var pen = i%8 == 0 ? major : minor;
                    dc.DrawLine(pen,new(i*cell,0),new(i*cell,side));
                    dc.DrawLine(pen,new(0,i*cell),new(side,i*cell));
                }
            }
        }
        map.Freeze();
        var brush = new DrawingBrush(map) {
            ViewboxUnits=BrushMappingMode.Absolute, Viewbox=new Rect(0,0,side,side)
        };
        brush.Freeze();
        return brush;
        bool Ground(int x,int y) => (uint)x < Size && (uint)y < Size && design.Land[y][x] != '.';
    }

    private void DrawMap()
    {
        const double cell = CellWidth;
        board.Background = TerrainBrush(design,GridLines.IsChecked == true,
            ShowAccess.IsChecked == true && design.Spawn is { } start ? LevelNpcPaths.Flood(design,start) : null,environment);
        ClearRoutePreview();
        board.Children.Clear();
        DrawNpcs(board,cell);
        if (design.Spawn is { } p)
        {
            double u=(p.X+.5)*cell, v=(p.Y+.5)*cell;
            double radius = p.X is 0 or Size-1 || p.Y is 0 or Size-1 ||
                design.Npcs.Any(n => Math.Abs(n.X-p.X)<=1 && Math.Abs(n.Y-p.Y)<=1) ? 5.5 : 10;
            var diamond = new Polygon { Points = new PointCollection {new(u,v-radius),new(u+radius,v),new(u,v+radius),new(u-radius,v)},
                Fill = Tone("#FFD76C"), Stroke = Brushes.White, StrokeThickness = 2, IsHitTestVisible = false };
            board.Children.Add(diamond);
            var letter = new TextBlock { Text = "S", Foreground = Tone("#3F2B18"), FontWeight = FontWeights.Bold,
                FontSize = radius*1.1, Width = 2*radius, TextAlignment = TextAlignment.Center, IsHitTestVisible = false };
            Canvas.SetLeft(letter,u-radius);
            Canvas.SetTop(letter,v-radius*.78);
            board.Children.Add(letter);
        }
        if (NpcMode) brushPreview.Visibility = Visibility.Hidden;
        board.Children.Add(brushPreview);
    }
}
