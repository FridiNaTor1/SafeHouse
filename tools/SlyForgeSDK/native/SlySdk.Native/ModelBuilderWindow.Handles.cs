using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    // One screen-space overlay. Geometry and hit testing use the same projected paths,
    // so a small component gets the same grab targets as a complete vehicle.
    private sealed class HandleLayer : FrameworkElement
    {
        internal Action<DrawingContext>? Draw;
        protected override void OnRender(DrawingContext dc) => Draw?.Invoke(dc);
    }

    private readonly HandleLayer overlay = new() { IsHitTestVisible = false };
    private static readonly Brush[] AxisBrushes = [Brushes.White, ColorBrush(0xff, 0x71, 0x78),
        ColorBrush(0x74, 0xe7, 0x9f), ColorBrush(0x78, 0xb5, 0xff)];
    private static readonly Brush HandleOutline = ColorBrush(0x14, 0x13, 0x20);
    private static readonly Brush HotHandle = ColorBrush(0xff, 0xcc, 0x54);
    private static readonly Brush FaceTint = ColorBrush(0xa6, 0x88, 0xff, 0x60);
    private MeshScaleAxis? hotAxis;

    private static SolidColorBrush ColorBrush(byte red, byte green, byte blue, byte alpha = 255)
    {
        var brush = new SolidColorBrush(Color.FromArgb(alpha, red, green, blue));
        brush.Freeze();
        return brush;
    }

    private readonly record struct DragProjection(Point3D Eye, Vector3D Forward, Vector3D Right, Vector3D Up,
        Point Center, double FocalLength, double Near, double Far)
    {
        internal double Depth(Point3D world) => Vector3D.DotProduct(world - Eye, Forward);
        internal Vector ProjectVector(Vector3D direction) =>
            new(Vector3D.DotProduct(direction, Right), -Vector3D.DotProduct(direction, Up));

        internal Point? Project(Point3D world)
        {
            double depth = Depth(world);
            return depth <= Near || depth >= Far ? null : Center + ProjectVector(world - Eye) * (FocalLength / depth);
        }
    }

    private DragProjection? Projection()
    {
        if (ModelViewport.Viewport is not { ActualWidth: > 0, ActualHeight: > 0 } view ||
            ModelViewport.Camera is not PerspectiveCamera camera) return null;
        var forward = camera.LookDirection;
        var right = Vector3D.CrossProduct(forward, camera.UpDirection);
        if (forward.LengthSquared < 1e-12 || right.LengthSquared < 1e-12) return null;
        forward.Normalize();
        right.Normalize();
        var center = new Point(view.ActualWidth / 2, view.ActualHeight / 2);
        return new(camera.Position, forward, right, Vector3D.CrossProduct(right, forward), center,
            center.X / Math.Tan(camera.FieldOfView * Math.PI / 360), camera.NearPlaneDistance, camera.FarPlaneDistance);
    }

    private readonly record struct Handle(MeshScaleAxis Axis, Vector3D Direction, Point Origin,
        Vector Line, Vector U, Vector V)
    {
        internal Point Ring(double radians) => Origin + U * Math.Cos(radians) + V * Math.Sin(radians);

        internal double Distance(Point p)
        {
            if (Axis == MeshScaleAxis.All) return Math.Max(0, (p - Origin).Length - 4);
            if (Line.LengthSquared > 0)
                return (p - (Origin + Line * Math.Clamp(Vector.Multiply(Line, p - Origin) / Line.LengthSquared, .2, 1 + 16 / Line.Length))).Length;
            double best = double.PositiveInfinity;
            Point previous = Origin + U;
            for (int i = 1; i <= 80; i++)
            {
                var current = Ring(i * Math.Tau / 80);
                var edge = current - previous;
                if (edge.LengthSquared > 1e-9)
                {
                    var fraction = Math.Clamp(Vector.Multiply(p - previous, edge) / edge.LengthSquared, 0, 1);
                    best = Math.Min(best, (p - (previous + fraction * edge)).LengthSquared);
                }
                previous = current;
            }
            return Math.Sqrt(best);
        }

        internal double Rotation(Point start, Vector delta)
        {
            double determinant = Vector.CrossProduct(U, V);
            // Rings seen edge-on have no stable plane inverse. Drag along their visible diameter.
            if (Math.Abs(determinant) < .1 * Math.Max(U.LengthSquared, V.LengthSquared))
            {
                Vector tangent = U.LengthSquared > V.LengthSquared ? U : V;
                return Vector.Multiply(delta, tangent) / tangent.LengthSquared * 90;
            }
            var center = Origin;
            var u = U;
            var v = V;
            Vector Local(Point p) => new(Vector.CrossProduct(p - center, v), Vector.CrossProduct(u, p - center));
            return Vector.AngleBetween(Local(start), Local(start + delta));
        }
    }

    private MeshEditTool ActiveTool => EditingMount ? MeshEditTool.Move : meshTool;
    private bool EditingMount => AttachmentFields.Visibility == Visibility.Visible && SelectedAttachment is not null;

    private void LocalAxesChanged(object sender, RoutedEventArgs e)
    {
        SetHotAxis(null);
        overlay.InvalidateVisual();
    }

    private Matrix3D AxisBasis(ModelBuilderPart part)
    {
        var basis = Matrix3D.Identity;
        if (ActiveTool == MeshEditTool.Scale || (!EditingMount && LocalAxes.IsChecked == true))
            basis.Rotate(ModelBuilderDocument.Orientation(part.Rotation));
        return basis;
    }

    private IEnumerable<Handle> Handles(DragProjection projection)
    {
        int selected = PartList.SelectedIndex;
        if (selected < 0 || selected >= parts.Length || IsDoorPreview || ActiveTool is MeshEditTool.Select or MeshEditTool.Face)
            yield break;
        var part = parts[selected];
        if (ActiveTool == MeshEditTool.Edge && pointSelection.Length != 2) yield break;
        var point = IsPointTool && pointSelection.Length > 0
            ? PointCenter(part) : ModelBuilderDocument.PivotOf(part);
        var world = EditingMount ? (previewMount ?? SelectedAttachment!.Position).ToPoint() : ModelBuilderDocument.Transform(part, point);
        if (projection.Project(world) is not { } center) yield break;

        yield return new(MeshScaleAxis.All, default, center, default, default, default);
        // Keep local rings fixed in their start frame while the selected mesh turns.
        var basis = AxisBasis(meshDrag is { } drag ? drag.Original[selected] : part);
        var radius = Math.Clamp(Math.Min(projection.Center.X, projection.Center.Y) * .45, 42, 84);
        Vector3D[] axes = [new(1, 0, 0), new(0, 1, 0), new(0, 0, 1)];
        for (int i = 0; i < 3; i++)
        {
            var axis = (MeshScaleAxis)(i + 1);
            var direction = basis.Transform(axes[i]);
            if (ActiveTool == MeshEditTool.Rotate)
            {
                var u = projection.ProjectVector(basis.Transform(axes[(i + 1) % 3])) * radius;
                var v = projection.ProjectVector(basis.Transform(axes[(i + 2) % 3])) * radius;
                yield return new(axis, direction, center, default, u, v);
            }
            else
            {
                Vector line = projection.ProjectVector(direction);
                // Looking straight down an axis, its button remains available in the axis strip.
                if (line.Length < .1) continue;
                line *= Math.Max(.62, line.Length) / line.Length * radius;
                yield return new(axis, direction, center, line, default, default);
            }
        }
    }

    private Handle? PickHandle(DragProjection projection, Point pointer)
    {
        Handle? best = null;
        double distance = 9;
        foreach (var handle in Handles(projection))
        {
            var candidate = handle.Distance(pointer);
            if (candidate < distance) { best = handle; distance = candidate; }
        }
        return best;
    }

    private void PaintHandles(DrawingContext dc)
    {
        if (Projection() is not { } projection || IsDoorPreview) return;
        if (meshTool == MeshEditTool.Face || UvOpen) PaintFace(dc, projection);
        PaintPointSelection(dc, projection);
        PaintResizeCorners(dc, projection);
        var labels = new List<Point>();
        foreach (var handle in Handles(projection).Reverse())
        {
            var selected = (meshDrag?.Axis ?? hotAxis ?? meshScaleAxis) == handle.Axis;
            var fill = selected ? HotHandle : AxisBrushes[(int)handle.Axis];
            var center = handle.Origin;
            if (handle.Axis == MeshScaleAxis.All)
            {
                Brush hub = ActiveTool == MeshEditTool.Pivot || hotAxis == MeshScaleAxis.All ? HotHandle :
                    ActiveTool == MeshEditTool.Vertex ? Brushes.Aquamarine : Brushes.WhiteSmoke;
                if (ActiveTool == MeshEditTool.Vertex)
                    dc.DrawRectangle(hub, new Pen(HandleOutline, 2), new Rect(center.X - 5, center.Y - 5, 10, 10));
                else
                {
                    dc.DrawEllipse(hub, new Pen(HandleOutline, 2), center, 7, 7);
                    dc.DrawEllipse(HandleOutline, null, center, 3, 3);
                }
                continue;
            }

            Point tag;
            if (ActiveTool == MeshEditTool.Rotate)
            {
                var ring = new StreamGeometry();
                using (var path = ring.Open())
                {
                    path.BeginFigure(handle.Ring(0), false, true);
                    for (int i = 1; i < 80; i++) path.LineTo(handle.Ring(i * Math.Tau / 80), true, true);
                }
                dc.DrawGeometry(null, new Pen(HandleOutline, 5), ring);
                dc.DrawGeometry(null, new Pen(fill, selected ? 3.5 : 2), ring);
                // Keep the labels of two rings which share a projected axis apart.
                var radial = handle.U.Length > handle.V.Length ? handle.U : handle.V;
                tag = center + radial * 1.2;
                if (labels.Any(p => (tag - p).Length < 24)) tag = center - radial * 1.2;
                if (labels.Any(p => (tag - p).Length < 24))
                    tag = center + (handle.U.Length > handle.V.Length ? handle.V : handle.U) * 1.2;
                labels.Add(tag);
            }
            else
            {
                var tip = center + handle.Line;
                var tangent = handle.Line / handle.Line.Length;
                dc.DrawLine(new Pen(HandleOutline, 5), center, tip);
                dc.DrawLine(new Pen(fill, selected ? 3.5 : 2.5), center, tip);
                if (ActiveTool == MeshEditTool.Scale)
                    dc.DrawRectangle(fill, new Pen(HandleOutline, 1.5), new Rect(tip.X - 6, tip.Y - 6, 12, 12));
                else
                {
                    var normal = new Vector(-tangent.Y, tangent.X);
                    var arrow = new StreamGeometry();
                    using (var path = arrow.Open())
                    {
                        path.BeginFigure(tip + tangent * 5, true, true);
                        path.LineTo(tip - tangent * 10 + normal * 6, true, false);
                        path.LineTo(tip - tangent * 10 - normal * 6, true, false);
                    }
                    dc.DrawGeometry(fill, new Pen(HandleOutline, 1.5), arrow);
                }
                tag = tip + tangent * 16;
            }
            var text = new FormattedText(handle.Axis.ToString(), CultureInfo.InvariantCulture, FlowDirection.LeftToRight,
                new Typeface("Segoe UI Semibold"), 12, fill, VisualTreeHelper.GetDpi(overlay).PixelsPerDip);
            dc.DrawEllipse(HandleOutline, null, tag, 9, 9);
            dc.DrawText(text, new Point(tag.X - text.Width / 2, tag.Y - text.Height / 2));
        }
    }

    private void InitializeHandles()
    {
        overlay.Draw = PaintHandles;
        ViewportGrid.Children.Add(overlay);
        ModelViewport.CameraChanged += (_, _) => overlay.InvalidateVisual();
        ModelViewport.SizeChanged += (_, _) => overlay.InvalidateVisual();
        ModelViewport.MouseLeave += (_, _) => SetHotAxis(null);
        ModelViewport.PreviewMouseWheel += (_, e) => { if (meshDrag is not null || boxStart.HasValue) e.Handled = true; };
    }

    private void SetHotAxis(MeshScaleAxis? axis)
    {
        if (hotAxis == axis) return;
        hotAxis = axis;
        ModelViewport.Cursor = axis.HasValue ? Cursors.Hand : null;
        overlay.InvalidateVisual();
    }
}
