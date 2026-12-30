using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    // Resize about the opposite corner of the local bounds, independent of the part's animation pivot.
    private readonly record struct CornerGrip(Point Position, ModelBuilderPoint Fixed, Point3D Anchor, Vector Diagonal, double Depth);

    private IEnumerable<CornerGrip> ResizeCorners(DragProjection projection)
    {
        int selected = PartList.SelectedIndex;
        if (ActiveTool != MeshEditTool.Scale || selected < 0 || IsDoorPreview || !CornerResize.IsChecked.GetValueOrDefault()) yield break;
        var part = parts[selected];
        var bounds = Rect3D.Empty;
        foreach (var vertex in part.Vertices) bounds.Union(vertex.ToPoint());
        var basis = ModelBuilderDocument.PartTransform(part);
        var handles = Handles(projection).ToArray();
        foreach (var x in Ends(bounds.X, bounds.SizeX))
        foreach (var y in Ends(bounds.Y, bounds.SizeY))
        foreach (var z in Ends(bounds.Z, bounds.SizeZ))
        {
            var corner = basis.Transform(new Point3D(x, y, z));
            var opposite = new ModelBuilderPoint(2*bounds.X + bounds.SizeX - x, 2*bounds.Y + bounds.SizeY - y,
                2*bounds.Z + bounds.SizeZ - z);
            var fixedPoint = basis.Transform(opposite.ToPoint());
            if (projection.Project(corner) is not { } start || projection.Project(fixedPoint) is not { } end ||
                (start - end).Length < 18 || handles.Any(h => h.Distance(start) < 11)) continue;
            yield return new(start, opposite, fixedPoint, start - end, projection.Depth(corner));
        }

        static double[] Ends(double start, double size) => size > 1e-8 ? [start, start+size] : [start];
    }

    private CornerGrip? PickCorner(DragProjection projection, Point pointer)
    {
        foreach (var grip in ResizeCorners(projection)
            .Where(grip => (pointer - grip.Position).Length <= 8)
            .OrderBy(grip => (pointer - grip.Position).Length).ThenBy(grip => grip.Depth))
            return grip;
        return null;
    }

    private void PaintResizeCorners(DrawingContext dc, DragProjection projection)
    {
        if (ActiveTool != MeshEditTool.Scale || IsDoorPreview) return;
        var outline = new Pen(HandleOutline, 1.8);
        foreach (var grip in ResizeCorners(projection))
        {
            var p = grip.Position;
            dc.DrawRoundedRectangle(Brushes.WhiteSmoke, outline, new Rect(p.X-4.5, p.Y-4.5, 9, 9), 1.5, 1.5);
        }
        if (meshDrag?.Corner is { } held && projection.Project(held.Anchor) is { } anchor)
            dc.DrawEllipse(HotHandle, outline, anchor, 5, 5);
    }

    private static double CornerFactor(CornerGrip grip, DragProjection projection, Vector offset)
    {
        // Perspective-correct distance along the projected diagonal. A near-camera grip cannot cross the eye plane.
        var ratio = 1 + Vector.Multiply(offset, grip.Diagonal) / grip.Diagonal.LengthSquared;
        var depth = projection.Depth(grip.Anchor);
        var delta = grip.Depth - depth;
        var denominator = grip.Depth - ratio * delta;
        var factor = denominator > 0 ? ratio * depth / denominator : 1000;
        var upper = delta < 0 ? (depth - projection.Near) / -delta : 1000;
        return Math.Clamp(factor, .001, Math.Max(.001, Math.Min(1000, upper)));
    }
}
