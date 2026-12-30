using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    // Stable local point indices, never triangle-corner indices. The final point is the Inspector's active one.
    // Replace instead of mutating the array, since undo records retain it.
    private int[] pointSelection = [];
    private bool IsPointTool => meshTool is MeshEditTool.Vertex or MeshEditTool.Edge;
    private int[] SingleVertex() => VertexList.SelectedIndex < 0 ? [] : [VertexList.SelectedIndex];

    private void InitPointTools()
    {
        MeshEdgeMode.Content = T("Rand", "Edge");
        CornerResize.Content = T("Hoekgrepen", "Corner handles");
        CornerResize.ToolTip = T("Sleep een witte hoek om te schalen. De overstaande hoek blijft vast.",
            "Drag a white corner to resize with the opposite corner pinned.");
        LockProportions.Content = T("Verhoudingen behouden", "Lock proportions");
        LockProportions.ToolTip = T("Vul één afmeting in. De andere assen schalen mee.", "Edit one dimension to scale all axes together.");
        SelectFacePoints.Content = T("Verplaats als groep", "Move face vertices");
        DivideEdge.Content = T("Splits in het midden", "Split at midpoint");
        SetEdgeLength.Content = T("Lengte (m)", "Length (m)");
        AutomationProperties.SetName(EdgeLength, (string)SetEdgeLength.Content);
        AllVertices.Content = T("Alle punten", "Select all");
        OneVertex.Content = T("Eén punt", "Single");
        PointLabel.Text = T("Actief punt · lokaal X / Y / Z", "Active vertex · local X / Y / Z");
        ApplyVertex.Content = T("Verplaats selectie", "Move selection");
        PointScaleLabel.Text = T("Schaal rond middelpunt (%)", "Scale about center (%)");
        AutomationProperties.SetName(PointScale, PointScaleLabel.Text);
        ScalePoints.Content = T("Schaal", "Scale");
        AlignLabel.Text = T("Lijn uit op actief punt", "Align to active vertex");
        PivotToSelection.Content = T("Draaipunt op middelpunt", "Pivot to selection center");
        PointGuide.Text = T("Shift+klik om punten toe te voegen of weg te halen. Ctrl+A kiest alle punten. Rechtsklik om punten toe te voegen aan de mesh.",
            "Shift-click vertices to extend or reduce the selection. Ctrl+A selects all vertices. Right-click to add geometry.");
    }

    private ModelBuilderPoint ConstrainDimensions(ModelBuilderPoint before, ModelBuilderPoint edited)
    {
        if (LockProportions.IsChecked != true || before == edited) return edited;
        double[] ratios = [edited.X / before.X, edited.Y / before.Y, edited.Z / before.Z];
        double changed = ratios.FirstOrDefault(r => r != 1, 1);
        if (ratios.Any(r => r != 1 && Math.Abs(r - changed) > 1e-8 * changed))
            throw new InvalidDataException(T("Wijzig één afmeting of ontgrendel de verhoudingen.", "Change one dimension or unlock proportions."));
        return new(before.X * changed, before.Y * changed, before.Z * changed);
    }

    private void RefreshPointPanel()
    {
        if (!IsPointTool || meshDrag is not null) return;
        var count = pointSelection.Length;
        bool edge = meshTool == MeshEditTool.Edge && count == 2;
        PointGuide.Visibility = meshTool == MeshEditTool.Vertex ? Visibility.Visible : Visibility.Collapsed;
        PointSummary.Text = count == 0 ? "" : edge
            ? T($"Rand {pointSelection[0]+1} – {pointSelection[1]+1}", $"Edge {pointSelection[0]+1} – {pointSelection[1]+1}")
            : meshTool == MeshEditTool.Edge ? T("Klik op een rand in 3D.", "Click an edge in 3D.")
            : T($"{count} van {SelectedPart?.Vertices.Length} punten", $"{count} of {SelectedPart?.Vertices.Length} vertices");
        EdgeActions.Visibility = edge ? Visibility.Visible : Visibility.Collapsed;
        GroupActions.Visibility = count > 1 ? Visibility.Visible : Visibility.Collapsed;
        if (edge && SelectedPart is { } part) EdgeLength.Text = Number(WorldEdgeLength(part));
    }

    private void ChoosePoints(int[] selection)
    {
        if (selection.Length == 0) return;
        refreshing = true;
        pointSelection = selection;
        VertexList.SelectedIndex = selection[^1];
        refreshing = false;
        UpdateVertexFields();
        MarkSelection();
    }

    private void ChooseVertex(int index, bool toggle)
    {
        if (!toggle) ChoosePoints([index]);
        else if (!pointSelection.Contains(index)) ChoosePoints([..pointSelection, index]);
        else if (pointSelection.Length > 1) ChoosePoints(pointSelection.Where(i => i != index).ToArray());
    }

    private void SelectPointsClick(object sender, RoutedEventArgs e)
    {
        if (SelectedPart is not { } part) return;
        SetMeshTool(MeshEditTool.Vertex);
        if (sender == AllVertices) ChoosePoints(Enumerable.Range(0, part.Vertices.Length).ToArray());
        else ChoosePoints(SingleVertex());
    }

    private void SelectFacePointsClick(object sender, RoutedEventArgs e)
    {
        if (selectedFace is not { } face) return;
        var (_, vertices) = ModelBuilderDocument.Mesh(parts[face.Part]);
        var points = faceTriangles.SelectMany(i => vertices[(i*3)..(i*3+3)]).Distinct().ToArray();
        SetMeshTool(MeshEditTool.Vertex);
        ChoosePoints(points);
    }

    private ModelBuilderPoint PointCenter(ModelBuilderPart part)
    {
        var sum = new Vector3D();
        foreach (var i in pointSelection) sum += (Vector3D)part.Vertices[i].ToPoint();
        var center = sum / pointSelection.Length;
        return new(center.X, center.Y, center.Z);
    }

    private void PivotToSelectionClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        EditPart(part => part with { Pivot = PointCenter(part) });
        SetMeshTool(MeshEditTool.Pivot);
    });

    private ModelBuilderPart EditPoints(ModelBuilderPart part, Func<int, ModelBuilderPoint> change)
    {
        var vertices = part.Vertices.ToArray();
        foreach (var i in pointSelection) vertices[i] = change(i);
        return vertices.SequenceEqual(part.Vertices) ? part : part with { Vertices = vertices };
    }

    private ModelBuilderPart ScaleSelection(ModelBuilderPart part, double factor)
    {
        if (!double.IsFinite(factor) || factor <= 0) throw new InvalidDataException(T("Gebruik een positieve waarde.", "Use a positive value."));
        if (Math.Abs(factor - 1) < 1e-12) return part;
        var center = PointCenter(part).ToPoint();
        return EditPoints(part, i =>
        {
            var next = center + (part.Vertices[i].ToPoint() - center) * factor;
            return new(next.X, next.Y, next.Z);
        });
    }

    private void ScalePointsClick(object sender, RoutedEventArgs e) =>
        TryEdit(() => EditPart(part => ScaleSelection(part, ReadNumber(PointScale) / 100)));

    private void AlignPointsClick(object sender, RoutedEventArgs e) => TryEdit(() => EditPart(part =>
    {
        var active = part.Vertices[VertexList.SelectedIndex];
        return EditPoints(part, i => ((Button)sender).Tag switch
        {
            "X" => part.Vertices[i] with { X = active.X },
            "Y" => part.Vertices[i] with { Y = active.Y },
            _ => part.Vertices[i] with { Z = active.Z }
        });
    }));

    private void CheckTriangles(ModelBuilderPart before, ModelBuilderPart after)
    {
        if (before.Vertices != after.Vertices && ModelBuilderDocument.Mesh(after).Vertices.Length < ModelBuilderDocument.Mesh(before).Vertices.Length)
            throw new InvalidDataException(T("Deze bewerking zou driehoeken laten verdwijnen.", "This edit would collapse triangles."));
    }

    private double WorldEdgeLength(ModelBuilderPart part) =>
        (ModelBuilderDocument.Transform(part, part.Vertices[pointSelection[0]]) -
         ModelBuilderDocument.Transform(part, part.Vertices[pointSelection[1]])).Length;

    private void SetEdgeLengthClick(object sender, RoutedEventArgs e) =>
        TryEdit(() => EditPart(part => ScaleSelection(part, ReadNumber(EdgeLength, WorldEdgeLength(part)) / WorldEdgeLength(part))));

    // The hit supplies the visible triangle. Use screen distance to choose its edge, including foreshortened sides.
    private int[] ClosestEdge(TopologyHit hit, DragProjection projection, Point pointer)
    {
        var (mesh, indices) = ModelBuilderDocument.Mesh(parts[hit.Part]);
        var best = double.PositiveInfinity;
        int[] edge = [];
        for (int i = 0; i < 3; i++)
        {
            int a = hit.Triangle * 3 + i, b = hit.Triangle * 3 + (i + 1) % 3;
            if (projection.Project(mesh.Positions[a]) is not { } start || projection.Project(mesh.Positions[b]) is not { } end) continue;
            var line = end - start;
            if (line.LengthSquared < 1e-9) continue;
            var t = Math.Clamp(Vector.Multiply(pointer - start, line) / line.LengthSquared, 0, 1);
            var distance = (pointer - start - t * line).LengthSquared;
            if (distance >= best) continue;
            best = distance;
            edge = [indices[a], indices[b]];
        }
        return edge;
    }

    private void DivideEdgeClick(object sender, RoutedEventArgs e)
    {
        if (SelectedPart is not { } part || pointSelection.Length != 2) return;
        var (_, indices) = ModelBuilderDocument.Mesh(part);
        for (int i = 0; i < indices.Length; i += 3)
        {
            double W(int k) => pointSelection.Contains(indices[k]) ? .5 : 0;
            var w = new ModelBuilderPoint(W(i), W(i+1), W(i+2));
            if (w.X + w.Y + w.Z != 1) continue;
            SelectFace(new(PartList.SelectedIndex, i / 3, w));
            EditFace(ModelBuilderMeshTool.AddVertex);
            return;
        }
    }

    private Point? boxStart;
    private Point boxEnd;

    private bool BeginPointBox(Point start)
    {
        if (SelectedPart is null || !ModelViewport.CaptureMouse()) return false;
        boxStart = boxEnd = start;
        ModelViewport.Focus();
        return true;
    }

    private void EndPointBox(bool save)
    {
        if (boxStart is not { } start) return;
        boxStart = null;
        if (ModelViewport.IsMouseCaptured) ModelViewport.ReleaseMouseCapture();
        overlay.InvalidateVisual();
        if (!save || Projection() is not { } projection || SelectedPart is not { } part) return;
        if (!MovedPastClickThreshold(boxEnd - start))
        {
            var vertex = FindProjectedVertex(part, projection, start);
            if (vertex >= 0) ChooseVertex(vertex, true);
            return;
        }
        // Box selection intentionally includes the back of the current part for through-cuts.
        var bounds = new Rect(start, boxEnd);
        var transform = ModelBuilderDocument.PartTransform(part);
        var selection = Enumerable.Range(0, part.Vertices.Length).Where(i =>
            projection.Project(transform.Transform(part.Vertices[i].ToPoint())) is { } p && bounds.Contains(p)).ToArray();
        ChoosePoints(selection);
    }

    private void PaintPointSelection(DrawingContext dc, DragProjection projection)
    {
        if (boxStart is { } origin) dc.DrawRectangle(FaceTint, new Pen(HotHandle, 1), new Rect(origin, boxEnd));
        var index = PartList.SelectedIndex;
        if (index < 0 || !IsPointTool || pointSelection.Length < 2) return;
        var part = parts[index];
        var outline = new Pen(HandleOutline, 2);
        Point? previous = null;
        foreach (var i in pointSelection)
        {
            if (projection.Project(ModelBuilderDocument.Transform(part, part.Vertices[i])) is not { } p) continue;
            if (meshTool == MeshEditTool.Edge && previous is { } start)
            {
                dc.DrawLine(new Pen(HandleOutline, 6), start, p);
                dc.DrawLine(new Pen(HotHandle, 3), start, p);
            }
            previous = p;
            dc.DrawEllipse(i == VertexList.SelectedIndex ? Brushes.Aquamarine : HotHandle, outline, p, 5, 5);
        }
    }
}
