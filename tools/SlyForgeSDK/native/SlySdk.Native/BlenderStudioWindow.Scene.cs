using Path = System.Windows.Shapes.Path;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

public partial class BlenderStudioWindow
{
    private GeometryModel3D[] surfaces = [];
    private MeshGeometry3D[] geometry = [];
    private Material[] materials = [];
    private Rect3D extents;
    private GltfAnimation.Clip? motion;
    private bool rotatingTime, playing;
    private double time, effectTime;
    private long timestamp;
    private bool Body => IsJetpack && ViewBody.IsChecked == true;
    private bool CanPlay => HasModel && (motion != null || (IsJetpack && current.Recipe.Flames && current.Recipe.Strength > 0));

    private void BuildScene()
    {
        extents = Rect3D.Empty;
        var group = new Model3DGroup();
        geometry = new MeshGeometry3D[parts.Length];
        materials = new Material[parts.Length];
        surfaces = new GeometryModel3D[parts.Length];
        for (int i = 0; i < parts.Length; i++)
        {
            var p = parts[i];
            extents.Union(p.Geometry.Bounds);
            var mesh = geometry[i] = new MeshGeometry3D
            {
                TextureCoordinates = p.Geometry.TextureCoordinates,
                TriangleIndices = p.Geometry.TriangleIndices,
                Positions = p.Geometry.Positions
            };
            var finish = new MaterialGroup();
            finish.Children.Add(new DiffuseMaterial(brush(p)));
            finish.Children.Add(new SpecularMaterial(new SolidColorBrush(Color.FromRgb(51,63,79)),36));
            materials[i] = finish;
            var model = surfaces[i] = new GeometryModel3D(mesh,finish) { BackMaterial = finish };
            group.Children.Add(model);
        }
        if (HasModel && extents.IsEmpty) throw new InvalidDataException(T("Dit model is leeg.","This model is empty."));
        ObjectModel.Content = HasModel ? group : null;
        time = effectTime = 0;
    }

    private void SearchParts(object sender,TextChangedEventArgs e)
    {
        if (ready && !updating) Filter();
    }

    private void Filter()
    {
        string term = PartSearch.Text.Trim();
        var subset = rows.Where(p => p.Label.Contains(term,StringComparison.OrdinalIgnoreCase) ||
            parts[p.Index].MaterialName?.Contains(term,StringComparison.OrdinalIgnoreCase) == true).ToArray();
        PartList.ItemsSource = subset;
        PartCount.Text = term == "" ? rows.Length.ToString() : $"{subset.Length}/{rows.Length}";
        if (HasModel && subset.Contains(rows[selected])) PartList.SelectedItem = rows[selected];
    }

    private void PartPicked(object sender,SelectionChangedEventArgs e)
    {
        if (!ready || updating || sender is not System.Windows.Controls.Primitives.Selector { SelectedItem: Row part }) return;
        Pick(part.Index);
    }

    private void Pick(int index)
    {
        if ((uint)index >= rows.Length) return;
        bool wasUpdating = updating;
        updating = true;
        try
        {
            if (selected < surfaces.Length)
                surfaces[selected].Material = surfaces[selected].BackMaterial = materials[selected];
            selected = index;
            if (!PartList.Items.Contains(rows[index])) { PartSearch.Clear(); Filter(); }
            PartList.SelectedItem = CompactParts.SelectedItem = rows[index];
            PartList.ScrollIntoView(rows[index]);
            var p = parts[index];
            var highlight = new MaterialGroup();
            highlight.Children.Add(materials[index]);
            highlight.Children.Add(new EmissiveMaterial(new SolidColorBrush(Color.FromRgb(28,20,5))));
            surfaces[index].Material = surfaces[index].BackMaterial = highlight;
            SceneLabel.Text = rows[index].Label;
            SceneLabel.ToolTip = $"{rows[index].Label}  ·  {p.Triangles:N0} " + T("driehoeken","triangles");
            SurfaceName.Text = p.MaterialName ?? (p.MaterialIndex is int n ? T($"Materiaal {n+1}",$"Material {n+1}") : T("Geen materiaal","No material"));
            ColorValue.Text = Hex(p.Color);
            DrawUV();
        }
        finally { updating = wasUpdating; }
    }

    private void PickModel(object sender,MouseButtonEventArgs e)
    {
        if (job != null || View.Viewport is not { } view) return;
        int target = -1;
        double distance = double.PositiveInfinity;
        VisualTreeHelper.HitTest(view,null,hit =>
        {
            if (hit is RayMeshGeometry3DHitTestResult ray && ray.DistanceToRayOrigin < distance &&
                ray.ModelHit is GeometryModel3D model && Array.IndexOf(surfaces,model) is int index && index >= 0)
                (distance,target) = (ray.DistanceToRayOrigin,index);
            return HitTestResultBehavior.Continue;
        },new PointHitTestParameters(e.GetPosition(view)));
        if (target < 0) return;
        Pick(target);
        if (e.ClickCount == 2) Fit(true);
        e.Handled = true;
    }

    private void GridChanged(object sender,RoutedEventArgs e)
    {
        if (ViewUV.IsChecked == true) DrawUV();
        else Floor.Visible = GridToggle.IsChecked == true;
    }

    private void PreviewMode(object sender,RoutedEventArgs e)
    {
        if (!ready || updating) return;
        bool uv = ViewUV.IsChecked == true;
        View.Visibility = uv ? Visibility.Hidden : Visibility.Visible;
        UvBoard.Visibility = uv ? Visibility.Visible : Visibility.Collapsed;
        ApplyPlacement();
        RefreshTimer();
        if (uv)
        {
            if (TabUV.IsChecked != true) TabUV.IsChecked = true;
            DrawUV();
        }
        else Fit();
    }

    private void ApplyPlacement()
    {
        Model3DGroup? body = null;
        var transform = Matrix3D.Identity;
        if (Body)
        {
            try { (body,transform) = placement(current.Recipe.Attachment); }
            catch (Exception issue) { ShowMessage(issue.Message,true); }
            if (body == null)
            {
                ShowMessage(T("Geen lokaal referentiemodel met deze bevestiging. Gebruik F5 voor de speltest.",
                    "No local reference with this joint. Press F5 to check the mount in game."),true);
                ViewModel.IsChecked = true;
                return;
            }
        }
        Character.Content = body;
        ObjectModel.Transform = Exhaust.Transform = new MatrixTransform3D(transform);
        var bounds = body?.Bounds ?? (HasModel ? extents : new Rect3D(-.5,0,-.5,1,1,1));
        double size = Math.Max(.05,Math.Max(bounds.SizeX,Math.Max(bounds.SizeY,bounds.SizeZ)));
        Floor.Center = HasModel ? new Point3D(bounds.X + bounds.SizeX/2,bounds.Y -.025*size,bounds.Z + bounds.SizeZ/2) : new Point3D();
        // Keep the grid density independent of the importer's world unit.
        Floor.Length = Floor.Width = 5 * size;
        Floor.MajorDistance = size;
        Floor.MinorDistance = size * .2;
        Floor.Thickness = .0042 * size;
        Floor.Visible = GridToggle.IsChecked == true;
        MouseHelp.Text = T("Rechts slepen om te draaien  ·  F voor overzicht","Right drag to orbit  ·  F to frame");
        MouseHelp.ToolTip = T("Klik om te selecteren. Dubbelklik om in te zoomen. Scrol om de afstand aan te passen.",
            "Click to select. Double-click to frame a part. Scroll to change the distance.");
    }

    private void FocusScene(object sender,RoutedEventArgs e)
    {
        if (ViewUV.IsChecked == true) ViewModel.IsChecked = true;
        Fit();
    }

    // Both jetpack templates face +Z in model space. A tail or other accessory
    // can move the centre of the character's bounding box behind the jetpack.
    // Frame the outside of the attachment in its actual mounted orientation.
    private static Vector3D MountView(Transform3D mount)
    {
        var face = mount.Transform(new Vector3D(0,0,1));
        face.Y = 0;
        if (face.LengthSquared < 1e-10) return new Vector3D(.63,.39,1.9);
        face.Normalize();
        return new Vector3D(1.7*face.X + .8*face.Z, .42, 1.7*face.Z - .8*face.X);
    }

    private void Fit(bool detail = false)
    {
        if (!HasModel)
        {
            View.Camera = new PerspectiveCamera(new(2.4,2.1,4.2),new(-2.4,-2.1,-4.2),new(0,1,0),46)
            {
                NearPlaneDistance = .001, FarPlaneDistance = 300
            };
            return;
        }
        var bounds = detail ? ObjectModel.Transform.TransformBounds(surfaces[selected].Bounds) :
            ObjectModel.Transform.TransformBounds(extents);
        if (Body && !detail && Character.Content != null) bounds.Union(Character.Content.Bounds);
        double size = Math.Max(.01,Math.Max(bounds.SizeX,Math.Max(bounds.SizeY,bounds.SizeZ)));
        double aspect = Math.Clamp(View.ActualWidth/Math.Max(1, View.ActualHeight),.25,6);
        var center = new Point3D(bounds.X + bounds.SizeX/2, bounds.Y + bounds.SizeY/2, bounds.Z + bounds.SizeZ/2);
        if (!detail && !Body && current.Recipe.Flames) center.Y -= size*(lips.Length == 2 ? .23 : .115);
        var offset = Body ? MountView(ObjectModel.Transform) : new Vector3D(.63,.39,1.9);
        offset.Normalize();
        double width = bounds.SizeX*Math.Abs(offset.Z) + bounds.SizeZ*Math.Abs(offset.X);
        double height = bounds.SizeY + (detail || Body || !current.Recipe.Flames ? .08 : lips.Length == 2 ? .64 : .42) * size;
        double distance = Math.Max(Math.Max(width,size*.63)*1.46, height * aspect * 1.33) + size*.35;
        var arm = offset*distance;
        View.Camera = new PerspectiveCamera(center + arm,-arm,new(0,1,0),46)
        {
            NearPlaneDistance = Math.Max(.0001,size*.001),
            FarPlaneDistance = Math.Max(100, size*300)
        };
    }

    private void ClipChanged(object sender,SelectionChangedEventArgs e)
    {
        if (!ready || updating || !HasModel || Clips.SelectedIndex < 0) return;
        Protect(() =>
        {
            Configure(current.Recipe with { Clip = Clips.SelectedIndex-1 });
            SyncClip();
            RenderFrame();
            Resume(true);
        });
    }

    private void SyncClip()
    {
        int index = current.Recipe.Clip;
        motion = index >= 0 && animation != null ? animation.Clips[index] : null;
        time = 0;
        if (motion is { Error: { } problem }) { MotionSummary.Text = problem; motion = null; }
        else MotionSummary.Text = motion == null
            ? IsJetpack ? T("Geen clip gekoppeld. De jetpack volgt de rug van het personage.",
                "No clip bound. The jetpack follows the character's back.") : T("Geen clip gekozen.","No clip selected.")
            : $"{motion.Name}   ·   {motion.Duration:0.00} s   ·   {motion.Channels.Select(c => c.Node).Distinct().Count()} " +
              T("bewegende delen","moving parts");
        Position.Maximum = Math.Max(.01,motion?.Duration ?? 1);
        Position.IsEnabled = motion != null;
        if (motion == null)
            for (int i = 0; i < parts.Length; i++) geometry[i].Positions = parts[i].Geometry.Positions;
        Clips.IsEnabled = animation != null;
        Resume(playing);
    }
    private void Play(object sender,RoutedEventArgs e) => Resume(!playing);
    private void Resume(bool start)
    {
        playing = start && CanPlay;
        PlayButton.Content = playing ? "\uE769" : "\uE768";
        timestamp = Stopwatch.GetTimestamp();
        RefreshTimer();
    }
    private void RefreshTimer()
    {
        PlayButton.IsEnabled = CanPlay;
        if (ready && IsVisible && playing && job == null && ViewUV.IsChecked != true && CanPlay)
        {
            if (!timer.IsEnabled) { timestamp = Stopwatch.GetTimestamp(); timer.Start(); }
        }
        else timer.Stop();
    }
    private void Seek(object sender,RoutedPropertyChangedEventArgs<double> e)
    {
        if (!ready || updating || rotatingTime || motion == null || job != null) return;
        Resume(false);
        time = e.NewValue;
        effectTime = time;
        RenderFrame();
    }

    private void Animate(object? sender,EventArgs e)
    {
        if (!ready || !IsActive || WindowState == WindowState.Minimized) return;
        double dt = Math.Min(.1,Stopwatch.GetElapsedTime(timestamp).TotalSeconds);
        timestamp = Stopwatch.GetTimestamp();
        effectTime += dt;
        if (motion is { Duration: > 0 }) time = (time + dt*current.Recipe.Speed) % motion.Duration;
        try { RenderFrame(); }
        catch (Exception issue) { Resume(false); ShowMessage(issue.Message,true); }
    }

    private void RenderFrame()
    {
        if (motion != null && animation != null)
        {
            var frame = animation.Sample(motion,time);
            for (int i = 0; i < parts.Length; i++) geometry[i].Positions = frame.Positions[i];
        }
        DisplayExhaust();
        rotatingTime = true;
        try { Position.Value = time; }
        finally { rotatingTime = false; }
        TimerLabel.Text = !HasModel ? "—" : motion == null ? T("Ruststand","Rest pose") : $"{time:0.00} / {motion.Duration:0.00} s";
    }

    private void UvResized(object sender, SizeChangedEventArgs e)
    {
        if (ready) DrawUV();
    }

    private void DrawUV()
    {
        if (ViewUV.IsChecked != true || parts.Length == 0) return;
        double size = Math.Floor(Math.Min(UvBoard.ActualWidth,UvBoard.ActualHeight) - 30);
        if (size <= 12) return;
        UvSquare.Width = UvSquare.Height = size + 2;
        UvDrawing.Children.Clear();
        var item = parts[selected];
        UvAlbedo.Source = item.BaseColor?.Pixels;
        UvSquare.Background = UvAlbedo.Source == null ? new SolidColorBrush(Color.FromRgb(17,30,51)) : Brushes.Black;
        if (GridToggle.IsChecked == true)
        {
            for (int i = 1; i < 16; i++)
            {
                var shade = new SolidColorBrush(Color.FromArgb((byte)(i%4 == 0 ? 114 : 40),124,160,197));
                UvDrawing.Children.Add(new Line { X1 = i*size/16, X2 = i*size/16, Y2 = size, Stroke = shade });
                UvDrawing.Children.Add(new Line { Y1 = i*size/16, Y2 = i*size/16, X2 = size, Stroke = shade });
            }
        }
        foreach (bool active in new[] { false, true })
        {
            var shape = new StreamGeometry();
            using (var ctx = shape.Open())
            {
                foreach (var part in parts.Where(p => (p.MaterialIndex == item.MaterialIndex) == active))
                {
                    var indices = part.Geometry.TriangleIndices;
                    var coords = part.Geometry.TextureCoordinates;
                    if (coords.Count != part.Geometry.Positions.Count) continue;
                    Point Vec(int j) => new(coords[indices[j]].X * size,coords[indices[j]].Y * size);
                    for (int n = 0; n+2 < indices.Count; n+=3)
                    {
                        ctx.BeginFigure(Vec(n),false,true);
                        ctx.LineTo(Vec(n+1),true,false);
                        ctx.LineTo(Vec(n+2),true,false);
                    }
                }
            }
            shape.Freeze();
            UvDrawing.Children.Add(new Path { Data = shape, Stroke = active ? Brushes.Gold : Brushes.SkyBlue,
                StrokeThickness = active ? 1.45 : .62, StrokeLineJoin = PenLineJoin.Round,
                Opacity = active ? 1 : .55, SnapsToDevicePixels = false });
        }
        MouseHelp.Text = T("Goud  ·  gekozen materiaal","Gold  ·  selected material");
    }
}
