using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private readonly record struct TopologyHit(int Part, int Triangle, ModelBuilderPoint Weights);
    private Point? topologyPress;

    private void InitializeTopologyEditing()
    {
        ExtrudeDistance.TextChanged += (_, _) => { if (ExtrudeDistance.IsKeyboardFocused) customExtrude = true; };
        ModelViewport.AddHandler(Mouse.PreviewMouseDownEvent, new MouseButtonEventHandler(BeginTopologyClick), true);
        ModelViewport.AddHandler(Mouse.PreviewMouseMoveEvent, new MouseEventHandler(TrackTopologyClick), true);
        ModelViewport.AddHandler(Mouse.PreviewMouseUpEvent, new MouseButtonEventHandler(EndTopologyClick), true);
    }

    private void BeginTopologyClick(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton == MouseButton.Right && meshDrag is null && !IsDoorPreview)
            topologyPress = e.GetPosition(this);
    }

    private void TrackTopologyClick(object sender, MouseEventArgs e)
    {
        if (topologyPress is { } start && MovedPastClickThreshold(e.GetPosition(this) - start))
            topologyPress = null;
    }

    private static bool MovedPastClickThreshold(Vector offset) =>
        Math.Abs(offset.X) >= SystemParameters.MinimumHorizontalDragDistance ||
        Math.Abs(offset.Y) >= SystemParameters.MinimumVerticalDragDistance;

    private void EndTopologyClick(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton != MouseButton.Right) return;
        var start = topologyPress;
        topologyPress = null;
        if (start is not { } press || MovedPastClickThreshold(e.GetPosition(this) - press) ||
            ModelViewport.Viewport is not { ActualWidth: > 0 } view) return;
        var position = e.GetPosition(view);
        if (!new Rect(0, 0, view.ActualWidth, view.ActualHeight).Contains(position) ||
            FindTopologyHit(view, position) is not { } hit) return;

        var originalParts = parts;
        // Let the camera controller release its mouse capture before opening a menu.
        Dispatcher.BeginInvoke(DispatcherPriority.Input, () =>
        {
            if (!IsLoaded || !ReferenceEquals(parts, originalParts)) return;
            SelectFace(hit);
            CreateTopologyMenu(hit, originalParts).IsOpen = true;
        });
    }

    private TopologyHit? FindTopologyHit(Viewport3D view, Point position)
    {
        var distance = double.PositiveInfinity;
        TopologyHit? found = null;
        VisualTreeHelper.HitTest(view, null, result =>
        {
            if (result is not RayMeshGeometry3DHitTestResult hit || hit.DistanceToRayOrigin >= distance ||
                !hits.TryGetValue(hit.ModelHit, out var target)) return HitTestResultBehavior.Continue;

            var triangle = hit.VertexIndex1 / 3;
            if (hit.VertexIndex2 / 3 != triangle || hit.VertexIndex3 / 3 != triangle ||
                triangle < 0 || triangle >= target.Vertices.Length / 3) return HitTestResultBehavior.Continue;

            double[] weights = new double[3];
            weights[hit.VertexIndex1 % 3] = hit.VertexWeight1;
            weights[hit.VertexIndex2 % 3] = hit.VertexWeight2;
            weights[hit.VertexIndex3 % 3] = hit.VertexWeight3;
            found = new(target.Part, triangle, new(weights[0], weights[1], weights[2]));
            distance = hit.DistanceToRayOrigin;
            return HitTestResultBehavior.Continue;
        }, new PointHitTestParameters(position));
        return found;
    }

    private bool customExtrude;
    private TopologyHit? selectedFace;
    private int[] faceTriangles = [];

    private void SelectFace(TopologyHit? hit)
    {
        if (hit is { } target) PartList.SelectedIndex = target.Part;
        selectedFace = hit;
        faceTriangles = hit is { } pick ? ModelBuilderDocument.VisibleFaceTriangles(parts[pick.Part], pick.Triangle) : [];
        FaceStatus.Text = hit is { } face
            ? T($"{parts[face.Part].Name} · zijde met {faceTriangles.Length} driehoeken", $"{parts[face.Part].Name} · face with {faceTriangles.Length} triangles")
            : T("Klik in de 3D-weergave op een zijde.", "Click a face in the 3D view.");
        FaceActions.IsEnabled = faceTriangles.Length > 0;
        if (hit is { } entry && !customExtrude)
        {
            var part = parts[entry.Part];
            var size = LocalExtents(part);
            var extent = new[] { size.X * part.Scale.X, size.Y * part.Scale.Y, size.Z * part.Scale.Z }
                .Where(x => x > 0).DefaultIfEmpty(.4).Min();
            ExtrudeDistance.Text = Number(Math.Clamp(Math.Round(extent / 4, 5), .00001, .1));
        }
        overlay.InvalidateVisual();
    }

    private void PaintFace(DrawingContext dc, DragProjection projection)
    {
        if (selectedFace is not { } face || MeshVisual.Content is not Model3DGroup model ||
            model.Children[face.Part] is not GeometryModel3D { Geometry: MeshGeometry3D mesh }) return;
        var path = new StreamGeometry();
        using (var shape = path.Open())
        {
            foreach (var triangle in faceTriangles)
            {
                int i = triangle * 3;
                if (i + 2 >= mesh.Positions.Count ||
                    projection.Project(mesh.Positions[i]) is not { } a ||
                    projection.Project(mesh.Positions[i + 1]) is not { } b ||
                    projection.Project(mesh.Positions[i + 2]) is not { } c) continue;
                shape.BeginFigure(a, true, true);
                shape.LineTo(b, true, false);
                shape.LineTo(c, true, false);
                if (triangle == face.Triangle)
                    dc.DrawEllipse(HotHandle, new Pen(HandleOutline, 2), new Point(
                        a.X * face.Weights.X + b.X * face.Weights.Y + c.X * face.Weights.Z,
                        a.Y * face.Weights.X + b.Y * face.Weights.Y + c.Y * face.Weights.Z), 5, 5);
            }
        }
        dc.DrawGeometry(FaceTint, new Pen(HotHandle, 1.5) { LineJoin = PenLineJoin.Round }, path);
    }

    private ContextMenu CreateTopologyMenu(TopologyHit hit, ModelBuilderPart[] originalParts)
    {
        var menu = new ContextMenu { PlacementTarget = ModelViewport, Placement = PlacementMode.MousePoint };
        void Add(string label, Action action)
        {
            var item = new MenuItem { Header = label };
            item.Click += (_, _) => { if (ReferenceEquals(parts, originalParts)) action(); };
            menu.Items.Add(item);
        }

        Add(T("Voeg hier een hoekpunt toe", "Add vertex here"), () => EditFace(ModelBuilderMeshTool.AddVertex));
        Add(T("Splits dichtstbijzijnde rand", "Split nearest edge"), () => EditFace(ModelBuilderMeshTool.SplitEdge));
        Add(T("Verplaats de punten van deze zijde", "Move face vertices"), () => SelectFacePointsClick(this, new()));
        Add(T("Zijde bewerken…", "Edit face…"), () => SetMeshTool(MeshEditTool.Face));
        Add(T("UV van deze zijde…", "Edit face UV…"), () =>
        {
            if (!UvOpen) SetUvOpen(true);
            SelectFace(hit);
            UpdateSurfacePreview();
        });
        Add(T("Plaats hier het draaipunt", "Place pivot here"), () => TryEdit(() =>
        {
            var (geometry, _) = ModelBuilderDocument.Mesh(parts[hit.Part]);
            int i = hit.Triangle * 3;
            var point = (Vector3D)geometry.Positions[i] * hit.Weights.X + (Vector3D)geometry.Positions[i + 1] * hit.Weights.Y +
                (Vector3D)geometry.Positions[i + 2] * hit.Weights.Z;
            var inverse = ModelBuilderDocument.PartTransform(parts[hit.Part]);
            inverse.Invert();
            var local = inverse.Transform((Point3D)point);
            EditPart(part => part with { Pivot = new(local.X, local.Y, local.Z) });
            SetMeshTool(MeshEditTool.Pivot);
        }));
        menu.Items.Add(new Separator());
        Add(T("Focus op onderdeel", "Frame selected"), FrameSelection);
        Add(IsolatePart.IsChecked == true ? T("Toon alles", "Show all") : T("Isoleer onderdeel", "Isolate selected"), ToggleIsolation);
        Add(T("Dupliceer", "Duplicate"), () => DuplicatePartClick(this, new()));
        Add(T("Verwijder onderdeel", "Delete part"), () => RemovePartClick(this, new()));
        return menu;
    }

    private void EditFaceClick(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string tag } && Enum.TryParse<ModelBuilderMeshTool>(tag, out var tool)) EditFace(tool);
    }

    private void EditFace(ModelBuilderMeshTool tool) => TryEdit(() =>
    {
        if (SelectedPart is not { } part) return;
        double amount = tool switch
        {
            ModelBuilderMeshTool.ExtrudeFace => ReadNumber(ExtrudeDistance),
            ModelBuilderMeshTool.InsetFace => ReadNumber(InsetAmount) / 100,
            _ => 0
        };
        var selection = selectedFace;
        var result = ModelBuilderDocument.EditMesh(part, selection?.Triangle ?? -1, selection?.Weights ?? default, tool,
            amount, out var updated, out int vertex);
        if (result == ModelBuilderMeshResult.Applied)
        {
            var next = parts.ToArray();
            next[PartList.SelectedIndex] = updated;
            Commit(next, PartList.SelectedIndex, vertex);
            if (tool is ModelBuilderMeshTool.AddVertex or ModelBuilderMeshTool.SplitEdge) SetMeshTool(MeshEditTool.Vertex);
            else if (tool is ModelBuilderMeshTool.ExtrudeFace or ModelBuilderMeshTool.InsetFace) SelectFace(selection);
            return;
        }
        BuilderStatus.Text = MeshIssue(result);
        BuilderStatus.Foreground = (Brush)FindResource("Failure");
    });

    private string MeshIssue(ModelBuilderMeshResult result) => result switch
        {
            ModelBuilderMeshResult.AtVertex => T("Hier zit al een hoekpunt.", "There is already a vertex here."),
            ModelBuilderMeshResult.Limit => T("Dit onderdeel bereikt de meshlimiet.", "This part reached its mesh limit."),
            ModelBuilderMeshResult.NonPlanar => T("Kies een vlakke zijde.", "Choose a planar face."),
            ModelBuilderMeshResult.InvalidAmount => T("Gebruik een afstand verschillend van nul of een insprong tussen 0 en 100%.",
                "Use a non-zero distance or an inset between 0 and 100%."),
            ModelBuilderMeshResult.Degenerate => T("De driehoeken zijn te klein. Probeer een ander punt of een andere afstand.",
                "Triangles are too small. Try another point or distance."),
            _ => T("Kies opnieuw een zijde.", "Select a face again.")
        };
}
