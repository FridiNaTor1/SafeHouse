using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Media.Media3D;
using System.IO;
using System.Windows.Media.Imaging;
using System.Windows.Automation;
using System.Globalization;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    // One world unit in the editor is one metre. The guest stores centimetres with Z up.
    private const double Limit = 5000, Step = .65, MapHalf = (Limit + 300) * Step;
    // Four rows is the largest supported node. Smaller cards collapse unused rows.
    private const double NodeWidth = 246, NodeHeight = 178, DotY = 72, DotGap = 29;
    private const string LocalDrag = "SlyForge.Logic.Item.v1";
    private readonly Dictionary<string, Model3DGroup> cache = [];
    private readonly Dictionary<Model3D, string> owners = [];
    private Rect focusArea;
    private Dragging? drag;
    private record Dragging(Point Down, string Id, bool IsNode, double X, double Y, LogicDocument Before, string Axis);
    private record Port(string Node, string Name, LogicType Type, bool Output);
    private Port? port;
    private Shape? guide;
    private Point? pan;
    private double SnapValue(double v, bool graph = false)
    {
        if (Snap.IsChecked!=true || Keyboard.Modifiers.HasFlag(ModifierKeys.Shift)) return Math.Round(v,2);
        double size = graph ? 12 : 25;
        return size * Math.Round(v / size);
    }
    private static Point Position(LogicObject o) => new(MapHalf + Step * o.X, MapHalf - Step * o.Y);
    private Point At(Point pt) => new(Math.Clamp(SnapValue((pt.X-MapHalf)/Step),-Limit,Limit),
                                      Math.Clamp(SnapValue((MapHalf-pt.Y)/Step),-Limit,Limit));
    private static Brush Colour(string hex)
    {
        var b = new SolidColorBrush((Color)ColorConverter.ConvertFromString(hex));
        b.Freeze(); return b;
    }
    private static readonly Brush FlowInk = Colour("#FFF4DF"), ObjectInk = Colour("#63D6FF"),
        BoolInk = Colour("#FF8488"), NumberInk = Colour("#AAE875");
    private static Brush PortBrush(LogicType t) => t switch
    {
        LogicType.Object => ObjectInk, LogicType.Bool => BoolInk,
        LogicType.Number => NumberInk, _ => FlowInk
    };

    private void PrepareBoard()
    {
        Board.PreviewMouseDown += (_,e) =>
        {
            if (e.ChangedButton == MouseButton.Middle && drag == null)
            {
                pan = e.GetPosition(Diagram);
                Board.CaptureMouse();
                e.Handled = true;
            }
        };
        Board.MouseRightButtonUp += (_, e) =>
        {
            if (page != Page.Network || e.OriginalSource != Board || busy || drag != null || pan != null) return;
            e.Handled = true;
            Board.Focus();
            ShowNodeMenu(e.GetPosition(Board), port);
        };
        Board.MouseLeftButtonUp += (_, e) =>
        {
            if (page != Page.Network || e.OriginalSource != Board || port == null || busy || drag != null || pan != null) return;
            e.Handled = true;
            ShowNodeMenu(e.GetPosition(Board),port);
        };
        Board.MouseLeftButtonDown += (_, e) =>
        {
            if (e.Handled || e.OriginalSource != Board) return;
            e.Handled = true;
            Board.Focus();
            if (page == Page.Network && !NumbersReady()) return;
            port = null; node = selected = null;
            Refresh();
        };
        Board.MouseMove += DragMoveBoard;
        Board.MouseUp += (_, e) =>
        {
            if (e.ChangedButton==MouseButton.Middle && pan != null)
            {
                pan = null;
                Board.ReleaseMouseCapture();
                e.Handled = true;
            }
            else if (e.ChangedButton==MouseButton.Left && drag is { } d)
            {
                drag = null;
                Board.ReleaseMouseCapture();
                if (d.IsNode && ActiveNode is { } n && n.Id == d.Id)
                {
                    e.Handled = true;
                    if (n.X == d.X && n.Y == d.Y) return;
                    Remember(d.Before);
                }
                else if (Revision(d.Before)!=Revision(Document)) Remember(d.Before);
                Refresh();
                e.Handled = true;
            }
        };
        Board.LostMouseCapture += (_, _) =>
        {
            if (drag == null && pan==null) return;
            CancelDrag();
            Refresh();
        };
        Diagram.PreviewMouseWheel += (_,e) =>
        {
            if (Keyboard.Modifiers != ModifierKeys.Control) return;
            Zoom(e.Delta>0 ? 1.15 : 1/1.15,e.GetPosition(Diagram));
            e.Handled=true;
        };
        Board.DragOver += (_, e) =>
        {
            e.Effects = e.Data.GetDataPresent(LocalDrag,false) ? DragDropEffects.Copy : DragDropEffects.None;
            e.Handled=true;
        };
        Board.Drop += (_,e) => e.Handled = DropOnBoard(e.Data,e.GetPosition(Board));
        Board.DragEnter += (_,e) =>
        {
            if (e.Data.GetDataPresent(LocalDrag,false)) Empty.Visibility = Visibility.Collapsed;
        };
        PrepareModel();
    }

    private bool DropOnBoard(IDataObject data, Point at)
    {
        if (data.GetData(LocalDrag,false) is not string payload) return false;
        try
        {
            if (page==Page.Plan) DropObject(payload,At(at));
            else if (page==Page.Network && payload.StartsWith("node:",StringComparison.Ordinal) &&
                Enum.TryParse<LogicKind>(payload[5..],out var kind) && Enum.IsDefined(kind))
                AddNode(kind,at);
            else return false;
        }
        catch(Exception ex) { SetNotice(ex.Message,true); }
        return true;
    }

    private static DataObject PaletteData(string payload)
    {
        var data = new DataObject();
        data.SetData(LocalDrag,payload,false);
        return data;
    }

    private void AddDrag(Button button, string payload)
    {
        Point? start = null;
        button.PreviewMouseLeftButtonDown += (_,e)=> start=e.GetPosition(button);
        button.PreviewMouseLeftButtonUp += (_,_)=> start=null;
        button.PreviewMouseMove += (_,e)=>
        {
            if (start is not { } p || e.LeftButton != MouseButtonState.Pressed ||
                (e.GetPosition(button)-p).Length < SystemParameters.MinimumHorizontalDragDistance+1) return;
            start=null;
            button.ReleaseMouseCapture();
            e.Handled=true;
            var data = PaletteData(payload);
            var prior = Empty.Visibility;
            Empty.Visibility=Visibility.Collapsed;
            if (DragDrop.DoDragDrop(button,data,DragDropEffects.Copy)==DragDropEffects.None) Empty.Visibility=prior;
        };
    }

    private void CancelDrag()
    {
        if (drag is { } d) Document=d.Before;
        drag=null; port=null; pan=null;
        if (modelGesture!=null) ReleaseModel();
        if (Board.IsMouseCaptured) Board.ReleaseMouseCapture();
    }

    private void StartDrag(MouseButtonEventArgs e, string id, bool graph, double x, double y, string axis = "xy")
    {
        if (busy || e.ChangedButton!=MouseButton.Left || drag!=null) return;
        e.Handled=true;
        Board.Focus();
        if (graph && !NumbersReady()) return;
        if (graph && Document.Nodes.Find(n => n.Id == id) is { } target) SelectCard(target);
        port=null;
        // A node click selects it. Copy the project (including its model data)
        // only after the pointer crosses the movement threshold.
        drag=new(e.GetPosition(Board),id,graph,x,y,graph ? Document : Document.Clone(),axis);
        if (!graph) { selected=id; node=null; }
        if (!Board.CaptureMouse()) drag=null;
        if (graph) return;
        RenderInspector();
        RenderShelf();
        DrawBoard();
    }

    private void DragMoveBoard(object sender, MouseEventArgs e)
    {
        if (pan == null && drag == null && port == null) return;
        MovePointer(e.GetPosition(pan != null ? Diagram : Board), e.LeftButton);
    }

    private void MovePointer(Point point, MouseButtonState left)
    {
        if (pan is { } p)
        {
            Diagram.ScrollToHorizontalOffset(Diagram.HorizontalOffset+p.X-point.X);
            Diagram.ScrollToVerticalOffset(Diagram.VerticalOffset+p.Y-point.Y);
            pan=point;
            return;
        }
        if (drag is not { } d)
        {
            if (port!=null && guide is System.Windows.Shapes.Path wire && Socket(port) is { } origin)
            {
                wire.Data = port.Output ? Curve(origin,point) : Curve(point,origin);
            }
            return;
        }
        if (left!=MouseButtonState.Pressed) return;
        var delta=point-d.Down;
        if (d.IsNode && ActiveNode is { } n && n.Id==d.Id)
        {
            if (delta.Length * Magnification.ScaleX < 3)
            {
                MoveCard(n,d.X,d.Y);
                return;
            }
            var x = Math.Clamp(SnapValue(d.X+delta.X,true),16,18000);
            var y = Math.Clamp(SnapValue(d.Y+delta.Y,true),16,18000);
            if (x==n.X && y==n.Y) return;
            if (ReferenceEquals(d.Before,Document)) drag = d with { Before = Document.Clone() };
            MoveCard(n, x, y);
            return;
        }
        else if (!d.IsNode && Thing is { } o && o.Id==d.Id)
        {
            if (delta.Length * Magnification.ScaleX < 3) return;
            if (d.Axis!="y") o.X=Math.Clamp(SnapValue(d.X+delta.X/Step),-Limit,Limit);
            if (d.Axis!="x") o.Y=Math.Clamp(SnapValue(d.Y-delta.Y/Step),-Limit,Limit);
            SetNotice($"{o.Name}    X  {N(o.X)}    Y  {N(o.Y)}    Z  {N(o.Z)} cm");
        }
        DrawBoard();
    }

    private void AtPosition(UIElement element, double x, double y, int z = 0)
    {
        Canvas.SetLeft(element,x);
        Canvas.SetTop(element,y);
        Panel.SetZIndex(element,z);
        Board.Children.Add(element);
    }

    private void FitView(object sender, RoutedEventArgs e) => Fit();
    private void ZoomClick(object sender, RoutedEventArgs e) =>
        Zoom(sender == Bigger ? 1.2 : 1/1.2,new Point(Diagram.ViewportWidth/2,Diagram.ViewportHeight/2));

    private readonly List<FrameworkElement> mapLabels=[];
    private void KeepReadable(FrameworkElement label)
    {
        mapLabels.Add(label);
        label.RenderTransformOrigin=new Point(.5,.5);
        ScaleLabel(label);
    }
    private void ScaleLabel(FrameworkElement label)
    {
        double zoom=Math.Clamp(1/Magnification.ScaleX, .7, 2);
        label.RenderTransform=new ScaleTransform(zoom,zoom);
    }

    private void SetZoom(double value, double h, double v)
    {
        Magnification.ScaleX=Magnification.ScaleY=value;
        foreach (var label in mapLabels) ScaleLabel(label);
        Diagram.UpdateLayout();
        Diagram.ScrollToHorizontalOffset(Math.Max(0,h));
        Diagram.ScrollToVerticalOffset(Math.Max(0,v));
    }

    private void Zoom(double factor, Point centre)
    {
        double old=Magnification.ScaleX;
        double scale=Math.Clamp(old*factor,.04,2.5);
        SetZoom(scale,(Diagram.HorizontalOffset+centre.X)*scale/old-centre.X,
            (Diagram.VerticalOffset+centre.Y)*scale/old-centre.Y);
    }

    private void Reveal(Point point)
    {
        if (page == Page.Model) return;
        double scale=Magnification.ScaleX;
        Diagram.ScrollToHorizontalOffset(scale*point.X-Diagram.ViewportWidth/2);
        Diagram.ScrollToVerticalOffset(scale*point.Y-Diagram.ViewportHeight/2);
    }

    private void Fit()
    {
        if (page==Page.Model)
        {
            if (Models.Content?.Bounds is { IsEmpty:false } rect)
                Viewport.ZoomExtents(rect,0);
            PaintHandles();
            return;
        }
        Diagram.UpdateLayout();
        if (Diagram.ViewportWidth<10 || Diagram.ViewportHeight<10 || focusArea.IsEmpty) return;
        double scale = Math.Clamp(Math.Min((Diagram.ViewportWidth-22)/Math.Max(1,focusArea.Width),
            (Diagram.ViewportHeight-22)/Math.Max(1,focusArea.Height)),.04,1.35);
        SetZoom(scale,(focusArea.X+focusArea.Width/2)*scale-Diagram.ViewportWidth/2,
            (focusArea.Y+focusArea.Height/2)*scale-Diagram.ViewportHeight/2);
    }

    private void DrawBoard(bool fit=false)
    {
        guide = null;
        ResetNetworkVisuals();
        mapLabels.Clear();
        if (page == Page.Model)
        {
            PreviewModels(fit);
            return;
        }
        Board.Children.Clear();
        var tile = page == Page.Network ? 24 : Step*25;
        var drawing = new GeometryDrawing(null, new Pen(Colour(page == Page.Network ? "#1D2B42" : "#263956"),.65),new RectangleGeometry(new Rect(0,0,tile,tile)));
        Board.Background=new DrawingBrush(drawing)
        {
            TileMode=TileMode.Tile,Viewport=new Rect(0,0,tile,tile),
            ViewportUnits=BrushMappingMode.Absolute,Stretch=Stretch.Fill
        };
        if (page==Page.Network) DrawNetwork(); else DrawMap();
        if (fit) Dispatcher.InvokeAsync(Fit,System.Windows.Threading.DispatcherPriority.Loaded);
    }

    private void DrawMap()
    {
        Board.Width = Board.Height = 2*MapHalf;
        focusArea=new Rect(MapHalf-184,MapHalf-141,368,282);
        foreach (bool x in new[] {true,false})
        {
            var line=new Line {X1=x?0:MapHalf,Y1=x?MapHalf:0,X2=x?Board.Width:MapHalf,Y2=x?MapHalf:Board.Height,
                Stroke=Colour(x?"#9B5664":"#408675"), StrokeThickness=1, IsHitTestVisible=false };
            AtPosition(line,0,0);
        }
        var start=new Border {Padding=new Thickness(10,4,10,4),CornerRadius=new CornerRadius(8),
            BorderBrush=Colour("#9FAED5"),BorderThickness=new Thickness(1),Background=Colour("#122139"),
            Child = new TextBlock {Text = "↑   "+T("Speler","Player")+"  ·  0, 0"},IsHitTestVisible=false};
        KeepReadable(start);
        start.Measure(new Size(300,100));
        AtPosition(start,MapHalf-start.DesiredSize.Width/2,MapHalf-12,1);
        foreach (var item in Document.Objects)
        {
            var center=Position(item);
            focusArea.Union(new Rect(center.X-79,center.Y-74,158,132));
            bool active = item.Id == selected;
            foreach (var trigger in Document.Nodes.Where(n=>n.Kind is LogicKind.EnterRadius or LogicKind.LeaveRadius &&
                ResolveObject(n)==item.Id && n.Value>0 && n.Value<=100000 &&
                !Document.Wires.Any(w => w.To == n.Id && w.Input == "value")).Take(4))
            {
                // LogicSource.inside measures XYZ. Show the initial sphere at player start height.
                double horizontalSquared = trigger.Value * trigger.Value - item.Z * item.Z;
                if (horizontalSquared <= 0) continue; // At tangency only the object centre qualifies.
                double r = Step * Math.Sqrt(horizontalSquared);
                // Clip extreme radii to the board without allocating an enormous surface.
                if (r > Board.Width*1.5) continue;
                var area=new Ellipse { Width=r*2,Height=r*2,Stroke=Colour(active?"#F5BB60":"#8B795D"),
                    StrokeThickness=1.6,StrokeDashArray=new DoubleCollection{5,4},
                    Fill=Colour(active?"#11F7C05A":"#07FED78B"),IsHitTestVisible=false};
                AtPosition(area,center.X-r,center.Y-r);
                if (active && r<485) focusArea.Union(new Rect(center.X-r,center.Y-r,2*r,2*r));
            }
            var tint = active ? "#FFCA74" : "#7CC7F7";
            var shape = new Polygon { Points=new PointCollection{new(31,1),new(60,56),new(31,45),new(2,56)},
                Fill=Colour(active?"#725637":"#214B77"),Stroke=Colour(tint),StrokeThickness=2,Cursor=Cursors.SizeAll,
                RenderTransform=new RotateTransform(-item.Yaw,31,31),ToolTip=item.Name };
            shape.MouseLeftButtonDown+=(_,e)=>StartDrag(e,item.Id,false,item.X,item.Y);
            AtPosition(shape,center.X-31,center.Y-31,active?5:3);
            var title = new Border { Background=Colour("#E8111C30"), Padding=new Thickness(6,3,6,3), CornerRadius=new CornerRadius(4),
                Child=new TextBlock {Text=item.Name,MaxWidth=135,TextTrimming=TextTrimming.CharacterEllipsis,Foreground=Colour(tint)},
                ToolTip=item.Name,Cursor=Cursors.SizeAll };
            KeepReadable(title);
            title.Measure(new Size(160,60));
            title.MouseLeftButtonDown+=(_,e)=>StartDrag(e,item.Id,false,item.X,item.Y);
            AtPosition(title,center.X-title.DesiredSize.Width/2,center.Y+39,active?6:4);
            if (!active) continue;
            foreach (bool x in new[]{true,false})
            {
                var ax = x ? "x":"y";
                var brush = Colour(x?"#FF7688":"#66DBA7");
                var end = new Point(center.X+(x?63:0),center.Y-(x?0:63));
                var handle = new Border {Width=21,Height=21,Background=brush,CornerRadius=new CornerRadius(11),
                    ToolTip=x?T("Verplaats langs X", "Move along X"):T("Verplaats langs Y","Move along Y"),
                    Cursor=x?Cursors.SizeWE:Cursors.SizeNS,
                    Child=new TextBlock {Text=ax.ToUpperInvariant(),HorizontalAlignment=HorizontalAlignment.Center,
                        VerticalAlignment=VerticalAlignment.Center,Foreground=Brushes.Black,FontWeight=FontWeights.SemiBold}};
                KeepReadable(handle);
                handle.MouseLeftButtonDown+=(_,e)=>StartDrag(e,item.Id,false,item.X,item.Y,ax);
                AtPosition(new Line {X1=0,Y1=0,X2=end.X-center.X,Y2=end.Y-center.Y,
                    Stroke=brush,StrokeThickness=2,IsHitTestVisible=false},center.X,center.Y,6);
                AtPosition(handle,end.X-10.5,end.Y-10.5,7);
            }
        }
    }

    private void PreviewModels(bool fit)
    {
        owners.Clear();
        modelInstances.Clear();
        var all = new Model3DGroup();
        foreach (var obj in Document.Objects)
        {
            if (!Document.Assets.TryGetValue(obj.Asset,out var glb)) continue;
            string id=GuestWorkspace.Hash(glb);
            if (!cache.TryGetValue(id,out var original))
            {
                try
                {
                    original = new Model3DGroup();
                    foreach (var p in GltfModels.Read(glb))
                    {
                        var mat = new DiffuseMaterial(MainWindow.CreateSurfaceBrush(p));
                        original.Children.Add(new GeometryModel3D(p.Geometry,mat){BackMaterial=mat});
                    }
                    original.Freeze();
                    if (cache.Count>=32) cache.Clear();
                    cache[id]=original;
                }
                catch(Exception ex) { SetNotice(obj.Name + " · " + ex.Message,true); continue; }
            }
            // Per-placement transforms. Shared mesh buffers are immutable.
            var group = new Model3DGroup();
            foreach (var part in original.Children.OfType<GeometryModel3D>())
            {
                var instance = new GeometryModel3D(part.Geometry,part.Material){BackMaterial=part.BackMaterial};
                owners.Add(instance,obj.Id);
                group.Children.Add(instance);
            }
            TransformPlacement(group,obj);
            modelInstances[obj.Id]=group;
            all.Children.Add(group);
        }
        Models.Content=all;
        PaintHandles();
        if (fit && !all.Bounds.IsEmpty)
        {
            var b=all.Bounds;
            var target=new Point3D(b.X+b.SizeX/2,b.Y+b.SizeY/2,b.Z+b.SizeZ/2);
            var v=new Vector3D(3,2,6);
            Viewport.Camera=new PerspectiveCamera(target+v,-v,new Vector3D(0,1,0),47){NearPlaneDistance=.01,FarPlaneDistance=500};
            Dispatcher.InvokeAsync(Fit,System.Windows.Threading.DispatcherPriority.Loaded);
        }
    }
}
