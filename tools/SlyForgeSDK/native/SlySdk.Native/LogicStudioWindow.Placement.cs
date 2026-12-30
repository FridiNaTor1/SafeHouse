using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    // One instance per placement. The immutable geometry stays shared.
    private readonly Dictionary<string, Model3DGroup> modelInstances = [];
    private readonly Dictionary<string, Point> handlePoints = [];
    private record ModelGesture(Point3D Center, Point Screen, Vector3D Normal, Point3D Anchor, Vector3D Axis);
    private ModelGesture? modelGesture;
    private static readonly Vector3D Up = new(0,1,0);
    private static readonly (string Name, Vector3D Axis, Brush Colour)[] MoveAxes =
    [
        ("x", new Vector3D(1,0,0), Colour("#FF777B")),
        ("y", new Vector3D(0,0,-1), Colour("#66E19A")),
        ("z", Up, Colour("#68B6FF"))
    ];

    private static void TransformPlacement(Model3DGroup group, LogicObject obj)
    {
        var transform = Matrix3D.Identity;
        transform.Rotate(new Quaternion(Up,obj.Yaw));
        transform.Translate(new Vector3D(obj.X*.01,obj.Z*.01,-obj.Y*.01));
        group.Transform = new MatrixTransform3D(transform);
    }

    private static bool Finite(Point p) => double.IsFinite(p.X) && double.IsFinite(p.Y);
    private static bool Finite(Point3D p) => double.IsFinite(p.X) && double.IsFinite(p.Y) && double.IsFinite(p.Z);

    private bool Pivot(out Point3D center, out Point screen)
    {
        center=default;
        screen=default;
        if (page!=Page.Model || Thing is not { } item || !modelInstances.TryGetValue(item.Id,out var model)
            || model.Bounds is not { IsEmpty:false } b || Viewport.Camera is not ProjectionCamera cam ||
            Viewport.Viewport.ActualWidth<30 || Viewport.Viewport.ActualHeight<30) return false;
        center=new Point3D(b.X+b.SizeX*.5,b.Y+b.SizeY*.5,b.Z+b.SizeZ*.5);
        if (!Finite(center) || Vector3D.DotProduct(cam.LookDirection,center-cam.Position)<=0) return false;
        screen=Viewport.Viewport.Point3DtoPoint2D(center);
        return Finite(screen);
    }

    private void PaintHandles()
    {
        ModelHandles.Children.Clear();
        handlePoints.Clear();
        if (!Pivot(out var pivot,out var origin)) return;
        var view = Viewport.Viewport;
        Point local = view.TranslatePoint(origin, ModelHandles);
        double radius = Math.Clamp(Math.Min(view.ActualWidth,view.ActualHeight)*.245,42,82);
        if (local.X < -radius || local.Y < -radius || local.X > view.ActualWidth+radius || local.Y > view.ActualHeight+radius) return;
        var edge = Colour("#091324");
        var gold = Colour("#FFD178");
        void Put(FrameworkElement element, Point p, int z)
        {
            Canvas.SetLeft(element,p.X);
            Canvas.SetTop(element,p.Y);
            Panel.SetZIndex(element,z);
            ModelHandles.Children.Add(element);
        }
        void Grip(string name, string label, Vector direction, Brush fill)
        {
            var end=local+direction;
            if (end.X<13 || end.X>view.ActualWidth-13 || end.Y<13 || end.Y>view.ActualHeight-13) return;
            handlePoints[name]=origin+direction;
            if (name!="yaw")
            {
                foreach (var paint in new[]{edge,fill})
                    Put(new Line { X1=local.X, Y1=local.Y, X2=end.X, Y2=end.Y,
                        Stroke=paint, StrokeThickness=paint==edge?4:2 },new Point(),1);
            }
            Put(new Border { Background=fill, Width=24, Height=24, CornerRadius=new(12),
                BorderBrush=edge, BorderThickness=new(1),
                Child=new TextBlock { Text=label, FontSize=13, FontWeight=FontWeights.SemiBold, Foreground=edge,
                    HorizontalAlignment=HorizontalAlignment.Center, VerticalAlignment=VerticalAlignment.Center } },
                end-new Vector(12,12),2);
        }
        foreach (var (name,axis,color) in MoveAxes)
        {
            Point projected=view.Point3DtoPoint2D(pivot+axis*.01);
            Vector d=projected-origin;
            if (!Finite(projected) || d.Length<.001) continue;
            d.Normalize();
            // Hide a handle instead of stacking two indistinguishable controls.
            if (handlePoints.Values.Any(p=>(p-(origin+d*radius)).Length < 26)) continue;
            Grip(name,name.ToUpperInvariant(),d*radius,color);
        }
        double turn=radius*.6;
        Put(new Ellipse { Width=turn*2,Height=turn*2,Stroke=gold,StrokeThickness=1.5,Opacity=.85 },
            local-new Vector(turn,turn),0);
        // Keep the rotation grip between the projected axes as the camera orbits.
        // Prefer the upper hemisphere when two equally open arcs are visible.
        double best = double.NegativeInfinity;
        Vector chosen = default;
        for (int i=0; i!=24; ++i)
        {
            double angle = Math.PI*i/12;
            var unit = new Vector(Math.Cos(angle), Math.Sin(angle));
            var pos = local+unit*turn;
            if (pos.X<13 || pos.X>view.ActualWidth-13 || pos.Y<13 || pos.Y>view.ActualHeight-13) continue;
            double clearance=1;
            foreach (var other in handlePoints.Values)
            {
                var toward = other-origin;
                toward.Normalize();
                clearance=Math.Min(clearance,1-Vector.Multiply(toward,unit));
            }
            double score=clearance-unit.Y*.08;
            if (score>best) { best=score; chosen=unit*turn; }
        }
        if (best>0) Grip("yaw","R",chosen,gold);
        Put(new Ellipse { Width=13,Height=13,Stroke=edge,StrokeThickness=2,Fill=Brushes.White },
            local-new Vector(6.5,6.5),3);
        handlePoints["xy"]=origin;
    }

    private string? HitGrip(Point p)
    {
        foreach (var (name,at) in handlePoints)
            if ((p-at).Length <= (name=="xy" ? 9:14)) return name;
        return null;
    }

    private void RevealModel(string id)
    {
        if (page!=Page.Model || !modelInstances.TryGetValue(id,out var model) || model.Bounds is not { IsEmpty:false } box) return;
        // A shelf selection should remain usable even after orbiting away from it.
        bool inView=Pivot(out _,out var p) && p.X>48 && p.Y>48 &&
            p.X<Viewport.Viewport.ActualWidth-48 && p.Y<Viewport.Viewport.ActualHeight-48;
        if (inView) return;
        double size=Math.Max(.15,Math.Max(box.SizeX,Math.Max(box.SizeY,box.SizeZ))*.35);
        Viewport.ZoomExtents(new Rect3D(box.X-size,box.Y-size,box.Z-size,
            box.SizeX+2*size, box.SizeY+2*size, box.SizeZ+2*size),0);
        PaintHandles();
    }

    private bool StartModelDrag(Point p,string axis,bool capture)
    {
        if (drag!=null || busy || Thing is not { } o || Viewport.Camera is not ProjectionCamera camera ||
            !Pivot(out var pivot,out var screen)) return false;
        Vector3D dir=MoveAxes.FirstOrDefault(a=>a.Name==axis).Axis;
        var normal=axis=="xy" ? Up : camera.LookDirection;
        if (dir.LengthSquared>0) normal-=dir*Vector3D.DotProduct(normal,dir);
        if (normal.LengthSquared<1e-10) return false;
        normal.Normalize();
        var forward=camera.LookDirection;
        forward.Normalize();
        if (Math.Abs(Vector3D.DotProduct(normal,forward))<.035 ||
            Viewport.Viewport.UnProject(p,pivot,normal) is not { } at || !Finite(at)) return false;
        if (capture && !Viewport.CaptureMouse()) return false;
        drag=new(p,o.Id,false,o.X,o.Y,Document.Clone(),axis);
        modelGesture=new(pivot,screen,normal,at,dir);
        Viewport.Cursor=axis=="yaw"?Cursors.Hand:Cursors.SizeAll;
        return true;
    }

    private void MoveModel(Point point)
    {
        if (drag is not { } d || modelGesture is not { } m || Thing is not { } o ||
            o.Id!=d.Id || !modelInstances.TryGetValue(d.Id,out var model)) return;
        var original=d.Before.Objects.First(x=>x.Id==d.Id);
        if ((point-d.Down).Length < 3)
        {
            o.X=d.X; o.Y=d.Y; o.Z=original.Z; o.Yaw=original.Yaw;
        }
        else if (d.Axis=="yaw")
        {
            if ((point-m.Screen).Length<5) return;
            double change=-Vector.AngleBetween(d.Down-m.Screen,point-m.Screen);
            if (!double.IsFinite(change)) return;
            double yaw=original.Yaw+change;
            o.Yaw=(Snap.IsChecked==true && !Keyboard.Modifiers.HasFlag(ModifierKeys.Shift)
                ? Math.Round(yaw/15)*15 : Math.Round(yaw,2))%360;
        }
        else
        {
            if (Viewport.Viewport.UnProject(point,m.Center,m.Normal) is not { } hit || !Finite(hit)) return;
            var delta=hit-m.Anchor;
            if (d.Axis!="xy") delta=m.Axis*Vector3D.DotProduct(m.Axis,delta);
            double AtLimit(double value) => Math.Clamp(SnapValue(value),-Limit,Limit);
            if (d.Axis is "x" or "xy") o.X=AtLimit(d.X+100*delta.X);
            if (d.Axis is "y" or "xy") o.Y=AtLimit(d.Y-100*delta.Z);
            if (d.Axis=="z") o.Z=AtLimit(original.Z+100*delta.Y);
        }
        TransformPlacement(model,o);
        PaintHandles();
        SetNotice($"{o.Name}    X  {N(o.X)}    Y  {N(o.Y)}    Z  {N(o.Z)} cm    ·    {N(o.Yaw)}°");
    }

    private void ReleaseModel()
    {
        modelGesture=null;
        if (Viewport.IsMouseCaptured) Viewport.ReleaseMouseCapture();
        Viewport.Cursor=null;
    }

    private void CommitModel()
    {
        if (modelGesture==null || drag is not { } d) return;
        drag=null;
        ReleaseModel();
        if (Revision(d.Before)!=Revision(Document)) Remember(d.Before);
        Refresh();
    }

    private void PrepareModel()
    {
        Viewport.CameraChanged+=(_,_)=>PaintHandles();
        Viewport.SizeChanged+=(_,_)=>PaintHandles();
        Viewport.PreviewMouseDown+=(_,e)=>
        {
            if (busy || page!=Page.Model) return;
            if (modelGesture!=null) { e.Handled=true; return; }
            if (e.ChangedButton!=MouseButton.Left) return;
            var pt=e.GetPosition(Viewport.Viewport);
            string? grip=HitGrip(pt);
            if (grip==null)
            {
                if (VisualTreeHelper.HitTest(Viewport.Viewport,pt) is not RayMeshGeometry3DHitTestResult hit ||
                    !owners.TryGetValue(hit.ModelHit,out var owner)) return;
                selected=owner;
                node=null;
                RenderInspector();
                RenderShelf();
                PaintHandles();
                grip="xy";
            }
            e.Handled=true;
            Viewport.Focus();
            if (!StartModelDrag(pt,grip,true))
                SetNotice(T("Draai de camera iets om deze as te verplaatsen.","Orbit a little to move along this axis."));
        };
        Viewport.PreviewMouseMove+=(_,e)=>
        {
            if (page!=Page.Model) return;
            var pt=e.GetPosition(Viewport.Viewport);
            if (modelGesture==null)
            {
                Viewport.Cursor=HitGrip(pt) switch { "yaw"=>Cursors.Hand, null=>null, _=>Cursors.SizeAll };
                return;
            }
            if (e.LeftButton!=MouseButtonState.Pressed) { CancelDrag(); Refresh(); return; }
            MoveModel(pt);
            e.Handled=true;
        };
        Viewport.PreviewMouseWheel+=(_,e)=> { if (modelGesture!=null) e.Handled=true; };
        Viewport.PreviewMouseUp+=(_,e)=>
        {
            if (e.ChangedButton!=MouseButton.Left || modelGesture==null) return;
            MoveModel(e.GetPosition(Viewport.Viewport));
            CommitModel();
            e.Handled=true;
        };
        Viewport.LostMouseCapture+=(_,_)=> { if (modelGesture!=null) { CancelDrag(); Refresh(); } };
        Viewport.AllowDrop=true;
        Viewport.PreviewDragOver+=(_,e)=>
        {
            e.Effects=e.Data.GetDataPresent(LocalDrag,false)?DragDropEffects.Copy:DragDropEffects.None;
            e.Handled=true;
        };
        Viewport.PreviewDrop+=(_,e)=>
        {
            e.Effects=DragDropEffects.None;
            e.Handled=true;
            if (busy || page!=Page.Model || e.Data.GetData(LocalDrag,false) is not string payload) return;
            Point p=e.GetPosition(Viewport.Viewport);
            if (Viewport.Viewport.UnProject(p,new Point3D(),Up) is not { } ground || !Finite(ground) ||
                Math.Max(Math.Abs(ground.X),Math.Abs(ground.Z))>Limit*.01)
            {
                SetNotice(T("Sleep naar het raster. Gebruik het bovenaanzicht als je vlak langs de grond kijkt.",
                    "Drop on the grid. Try top view if the camera is level with the ground."),true);
                return;
            }
            Point target=new(SnapValue(100*ground.X),SnapValue(-100*ground.Z));
            int count=Document.Objects.Count;
            try
            {
                DropObject(payload,target);
                if (Document.Objects.Count>count) e.Effects=DragDropEffects.Copy;
            }
            catch(Exception ex) { SetNotice(ex.Message,true); }
        };
    }

    private void DropObject(string payload, Point at)
    {
        if (payload is "shape:box" or "shape:cylinder" or "shape:beacon") AddShape(payload[6..],at);
        else if (payload.StartsWith("asset:",StringComparison.Ordinal) && Document.Assets.ContainsKey(payload[6..]))
            AddInstance(payload[6..],Document.Objects.FirstOrDefault(o=>o.Asset==payload[6..])?.Name ?? "GLB",at);
    }
}
