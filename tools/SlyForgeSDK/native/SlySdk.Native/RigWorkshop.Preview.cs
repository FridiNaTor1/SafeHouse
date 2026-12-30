using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;
using HelixToolkit.Wpf;
using Vector4 = System.Numerics.Vector4;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    private MeshGeometry3D[] meshes = [];
    private readonly Dictionary<Model3D,RigWorkshopDocument.Bone> selectable = [];
    private readonly Dictionary<Model3D,(int Node,int Primitive)> skinned = [];
    private readonly Rectangle meshSelection = new()
    {
        Stroke = new SolidColorBrush(Color.FromArgb(188,255,209,119)), StrokeThickness = 1,
        StrokeDashArray = new DoubleCollection { 5,4 }, IsHitTestVisible = false, Visibility = Visibility.Collapsed
    };
    private Model3DGroup group = new();
    private GltfAnimation.Frame? frame;
    private double? ghostTime;
    private readonly List<Ellipse> handles = [];
    private readonly List<Line> links = [];

    private void BuildMesh()
    {
        frame = null;
        ghostTime = null;
        GhostModel.Content = null;
        group = new Model3DGroup();
        selectable.Clear();
        skinned.Clear();
        var counts = new Dictionary<int,int>();
        var parts = doc.Bones.ToDictionary(bone => bone.Id);
        meshes = doc.Animation.Parts.Select(part =>
        {
            var mesh = new MeshGeometry3D { TextureCoordinates = part.Geometry.TextureCoordinates, TriangleIndices = part.Geometry.TriangleIndices };
            var material = new DiffuseMaterial(surfaceBrush(part));
            var model = new GeometryModel3D(mesh,material) { BackMaterial = material };
            group.Children.Add(model);
            if (parts.TryGetValue(part.NodeOrdinal,out var bone)) selectable.Add(model,bone);
            else if (part.NodeOrdinal >= 0)
            {
                var partIndex = counts.GetValueOrDefault(part.NodeOrdinal);
                skinned.Add(model,(part.NodeOrdinal,partIndex));
                counts[part.NodeOrdinal] = partIndex+1;
            }
            return mesh;
        }).ToArray();
        Model.Content = ShowMesh.IsChecked == true ? group : null;
    }

    // Imported rigid parts can have coincident origins. Select by the visible face as well as by the joint handle.
    private void PickPart(object sender,MouseButtonEventArgs e)
    {
        if (e.ClickCount != 1 || View.Viewport is not { } view) return;
        Guard(() =>
        {
            var point = e.GetPosition(view);
            if (BeginJointDrag(point)) { e.Handled = true; return; }
            if (ShowMesh.IsChecked != true) return;
            var clicked = PartAt(view,point);
            if (clicked == null) return;
            PickBone(clicked);
            e.Handled = true;
        });
    }

    internal RigWorkshopDocument.Bone? PartAt(Viewport3D view,Point point)
    {
        RayMeshGeometry3DHitTestResult? result = null;
        var nearest = double.PositiveInfinity;
        VisualTreeHelper.HitTest(view,null,hit =>
        {
            if (hit is RayMeshGeometry3DHitTestResult ray && ray.DistanceToRayOrigin < nearest
                && (selectable.ContainsKey(ray.ModelHit) || skinned.ContainsKey(ray.ModelHit)))
            {
                nearest = ray.DistanceToRayOrigin;
                result = ray;
            }
            return HitTestResultBehavior.Continue;
        }, new PointHitTestParameters(point));
        if (result == null) return null;
        if (selectable.TryGetValue(result.ModelHit,out var part)) return part;
        var skin = skinned[result.ModelHit];
        return doc.JointAt(skin.Node,skin.Primitive,result);
    }

    private void PickBone(RigWorkshopDocument.Bone clicked)
    {
        Stop();
        if (!BoneMatch(clicked))
        {
            syncing = true;
            try { RevealBone(clicked); ReloadBones(); }
            finally { syncing = false; }
        }
        Bones.SelectedItem = clicked;
        if (Bones.SelectedItem is { } selected) Bones.ScrollIntoView(selected);
    }

    private void DrawSelection(Viewport3D view,ProjectionCamera camera)
    {
        meshSelection.Visibility = Visibility.Collapsed;
        if (ShowMesh.IsChecked != true || selectable.Count <= 1) return;
        var bounds = Rect3D.Empty;
        foreach (var (model,part) in selectable) if (part.Id == node) bounds.Union(model.Bounds);
        if (bounds.IsEmpty) return;
        var corners = Enumerable.Range(0,8).Select(i => new Point3D(
            bounds.X+((i&1)==0 ? 0 : bounds.SizeX),
            bounds.Y+((i&2)==0 ? 0 : bounds.SizeY),
            bounds.Z+((i&4)==0 ? 0 : bounds.SizeZ))).ToArray();
        if (corners.Any(point => Vector3D.DotProduct(point-camera.Position,camera.LookDirection) <= 0)) return;
        var area = Rect.Empty;
        foreach (var point in view.Point3DtoPoint2D(corners))
        {
            if (!double.IsFinite(point.X) || !double.IsFinite(point.Y)) return;
            area.Union(point);
        }
        area.Inflate(3,3);
        if (!Overlay.Children.Contains(meshSelection)) Overlay.Children.Add(meshSelection);
        Canvas.SetLeft(meshSelection,area.X);
        Canvas.SetTop(meshSelection,area.Y);
        meshSelection.Width = area.Width;
        meshSelection.Height = area.Height;
        meshSelection.Visibility = Visibility.Visible;
    }

    private void Render(Vector4? value = null)
    {
        var clip = ActiveMotion;
        var track = Track;
        if (value.HasValue && track == null)
        {
            track = new(node,kind,false,-1,[0],[value.Value],null,null);
            clip = clip with { Channels = [.. clip.Channels,track] };
        }
        frame = doc.Animation.Sample(clip,time,value.HasValue ? track : null,value.GetValueOrDefault());
        for (int i = 0; i < meshes.Length; i++) meshes[i].Positions = frame.Positions[i];
        DrawGhost();
        DrawRig();
    }

    private void RefreshGhost(object sender,RoutedEventArgs e) => Guard(DrawGhost);

    private void DrawGhost()
    {
        double? reference = null;
        if (Ghost.IsChecked == true && Track is { } track && time > track.Times[0])
        {
            var before = Array.BinarySearch(track.Times,(double)(float)time);
            before = (before < 0 ? ~before : before)-1;
            if (before >= 0) reference = track.Times[before];
        }
        if (reference == ghostTime) return;
        if (reference is not { } at)
        {
            ghostTime = null;
            GhostModel.Content = null;
            return;
        }
        // The reference frame is independent of the current transform preview, so cache it between keys.
        var sample = doc.Animation.Sample(ActiveMotion,at);
        var translucent = new DiffuseMaterial(new SolidColorBrush(Color.FromArgb(58,127,170,255)));
        var ghost = new Model3DGroup();
        for (int i = 0; i < meshes.Length; i++)
        {
            var mesh = new MeshGeometry3D { TriangleIndices = meshes[i].TriangleIndices, Positions = sample.Positions[i] };
            ghost.Children.Add(new GeometryModel3D(mesh,translucent));
        }
        GhostModel.Content = ghost;
        ghostTime = at;
    }

    private void FrameModel(object sender,RoutedEventArgs e) => FitModel();

    private (Point3D Eye,Vector3D Look,Vector3D Up)? fittedCamera;

    // Keep an automatically framed model visible after a large edit. A user who deliberately
    // orbited or zoomed in retains their chosen view until they press Fit view again.
    private void KeepMotionInView(bool clipChanged)
    {
        if (!IsLoaded || View.Camera is not { } camera ||
            fittedCamera != (camera.Position,camera.LookDirection,camera.UpDirection) ||
            View.Viewport is not { ActualWidth: > 1,ActualHeight: > 1 } view || group.Bounds.IsEmpty) return;
        if (!clipChanged)
        {
            var box = group.Bounds;
            var corners = Enumerable.Range(0,8).Select(i => new Point3D(
                box.X+((i&1)==0 ? 0 : box.SizeX), box.Y+((i&2)==0 ? 0 : box.SizeY),
                box.Z+((i&4)==0 ? 0 : box.SizeZ))).ToArray();
            if (corners.All(c => Vector3D.DotProduct(c-camera.Position,camera.LookDirection)>0) &&
                view.Point3DtoPoint2D(corners).All(p => p.X >= 2 && p.Y >= 2 &&
                    p.X <= view.ActualWidth-2 && p.Y <= view.ActualHeight-2)) return;
        }
        FitModel();
    }

    private void FitModel()
    {
        var bounds = group.Bounds;
        if (bounds.IsEmpty) return;
        // Frame the motion, including the peak of a thrust, instead of fitting only the first pose.
        // Keep the sampling work bounded for dense character clips.
        var points = Math.Max(1,meshes.Sum(mesh => mesh.Positions.Count));
        var limit = Math.Clamp(750_000/points,3,17);
        var times = ActiveMotion.Channels.SelectMany(c => c.Times).Distinct().Take(limit+1).ToArray();
        if (times.Length > limit)
            times = Enumerable.Range(0,limit).Select(i => ActiveMotion.Duration*i/(limit-1)).ToArray();
        foreach (var t in times)
        {
            if (t == time) continue;
            foreach (var positions in doc.Animation.Sample(ActiveMotion,t).Positions)
                foreach (var position in positions) bounds.Union(position);
        }
        var center = new Point3D(bounds.X + bounds.SizeX/2,bounds.Y + bounds.SizeY/2,bounds.Z + bounds.SizeZ/2);
        var size = Math.Max(.001,Math.Max(bounds.SizeX,Math.Max(bounds.SizeY,bounds.SizeZ)));
        var direction = new Vector3D(.32,.23,1);
        View.Camera = new PerspectiveCamera(center + direction * (size * 2.4), -direction * (size * 2.4),new Vector3D(0,1,0),45)
            { NearPlaneDistance = size * .002, FarPlaneDistance = size * 100 };
        var border = size * .11;
        View.ZoomExtents(new Rect3D(bounds.X-border,bounds.Y-border,bounds.Z-border,
            bounds.SizeX+2*border,bounds.SizeY+2*border,bounds.SizeZ+2*border),0);
        fittedCamera = (View.Camera.Position,View.Camera.LookDirection,View.Camera.UpDirection);
    }

    private void ShowBones(object sender,RoutedEventArgs e)
    {
        if (ShowMesh.IsChecked != true && ShowRig.IsChecked != true)
        {
            if (sender == ShowMesh) ShowRig.IsChecked = true;
            else ShowMesh.IsChecked = true;
        }
        Model.Content = ShowMesh.IsChecked == true ? group : null;
        UpdateMoveTools();
        DrawRig();
    }

    private void DrawRig()
    {
        if (frame == null || View.Viewport is not { ActualWidth: > 1,ActualHeight: > 1 } view || View.Camera is not { } camera) return;
        Overlay.Visibility = ShowRig.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        if (ShowRig.IsChecked != true) return;
        DrawSelection(view,camera);
        // A selected joint must always get a drag handle, even on large imported rigs.
        var visible = doc.Bones.Where(b => b.Id != node && (doc.Bones.Length <= 512 || b.Joint)).Take(2047)
            .Append(doc.Bones.First(b => b.Id == node)).ToArray();
        var world = visible.Select(b => frame.WorldTransforms[b.Id].Transform(new Point3D())).ToArray();
        var projected = view.Point3DtoPoint2D(world);
        var points = visible.Zip(projected).Zip(world)
            .Where(item => double.IsFinite(item.First.Second.X) && double.IsFinite(item.First.Second.Y) &&
                Vector3D.DotProduct(item.Second-camera.Position,camera.LookDirection)>0)
            .ToDictionary(item => item.First.First.Id,item => item.First.Second);
        int n = 0, l = 0;
        foreach (var bone in visible)
        {
            if (!points.TryGetValue(bone.Id,out var pos)) continue;
            bool selected = bone.Id == node;
            if (points.TryGetValue(bone.Parent,out var parent))
            {
                if (l == links.Count)
                {
                    var line = new Line { StrokeThickness = 2, IsHitTestVisible = false };
                    Overlay.Children.Add(line);
                    links.Add(line);
                }
                var link = links[l++];
                link.X1 = parent.X; link.Y1 = parent.Y; link.X2 = pos.X; link.Y2 = pos.Y;
                link.Stroke = selected ? Brushes.Turquoise : Brushes.LightGoldenrodYellow;
                link.Visibility = Visibility.Visible;
            }
            if (n == handles.Count)
            {
                var dot = new Ellipse { Stroke = Brushes.Black, StrokeThickness = 1.5 };
                Overlay.Children.Add(dot);
                handles.Add(dot);
            }
            var marker = handles[n++];
            marker.Visibility = Visibility.Visible;
            marker.Width = marker.Height = selected ? 15 : 10;
            marker.Fill = selected ? Brushes.Gold : bone.Joint ? Brushes.LightSteelBlue : Brushes.Lavender;
            marker.Tag = bone;
            marker.ToolTip = bone.Name;
            Panel.SetZIndex(marker,selected ? 2 : 1);
            Canvas.SetLeft(marker,pos.X - marker.Width/2);
            Canvas.SetTop(marker,pos.Y - marker.Height/2);
        }
        for (; n < handles.Count; n++) handles[n].Visibility = Visibility.Collapsed;
        for (; l < links.Count; l++) links[l].Visibility = Visibility.Collapsed;
    }
}
