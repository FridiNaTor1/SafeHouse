using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private sealed record MeshDrag(ModelBuilderPart[] Original, int Part, int Vertex, Point Start, Point3D Center,
        Matrix3D WorldToLocal, double UnitsPerPixel, MeshEditTool Tool, MeshScaleAxis Axis, Handle? Handle,
        DragProjection Projection, ModelBuilderAttachmentPoint? Mount, CornerGrip? Corner = null);

    private const double MeshHandleRadius = 12;

    private MeshDrag? meshDrag;

    private (int Part, int Vertex)? FindModelVertex(Viewport3D view, Point position)
    {
        (int Part, int Vertex)? found = null;
        var distance = double.PositiveInfinity;
        VisualTreeHelper.HitTest(view, null, result =>
        {
            if (result is not RayMeshGeometry3DHitTestResult hit || hit.DistanceToRayOrigin >= distance ||
                !hits.TryGetValue(hit.ModelHit, out var target))
                return HitTestResultBehavior.Continue;
            found = (target.Part, target.Vertices[hit.VertexWeight1 >= hit.VertexWeight2 && hit.VertexWeight1 >= hit.VertexWeight3
                ? hit.VertexIndex1 : hit.VertexWeight2 >= hit.VertexWeight3 ? hit.VertexIndex2 : hit.VertexIndex3]);
            distance = hit.DistanceToRayOrigin;
            return HitTestResultBehavior.Continue;
        }, new PointHitTestParameters(position));
        return found;
    }

    private void BeginMeshDrag(object sender, MouseButtonEventArgs e)
    {
        if (IsDoorPreview || ModelViewport.Viewport is not { } view || Projection() is not { } projection) return;
        BeginMeshDragAt(view, projection, e.GetPosition(view), e);
    }

    private void BeginMeshDragAt(Viewport3D view, DragProjection projection, Point start, MouseButtonEventArgs e)
    {
        if (ActiveTool == MeshEditTool.Select) return;
        if (ActiveTool == MeshEditTool.Face)
        {
            SelectFace(FindTopologyHit(view, start));
            if (selectedFace is { } face && ModelViewport.CaptureMouse())
            {
                var origin = parts[face.Part];
                var (geometry, _) = ModelBuilderDocument.Mesh(origin);
                int i = face.Triangle * 3;
                var centerPoint = (Point3D)((Vector3D)geometry.Positions[i] * face.Weights.X +
                    (Vector3D)geometry.Positions[i + 1] * face.Weights.Y +
                    (Vector3D)geometry.Positions[i + 2] * face.Weights.Z);
                var normal = geometry.Normals[i];
                meshDrag = new(parts, face.Part, VertexList.SelectedIndex, start, centerPoint, Matrix3D.Identity,
                    Math.Max(.01, projection.Depth(centerPoint)) / projection.FocalLength, MeshEditTool.Face, MeshScaleAxis.All,
                    new Handle(MeshScaleAxis.All, normal, start, default, default, default), projection, null);
            }
            ModelViewport.Focus();
            e.Handled = true;
            return;
        }

        if (ActiveTool == MeshEditTool.Vertex && Keyboard.Modifiers.HasFlag(ModifierKeys.Shift))
        {
            e.Handled = BeginPointBox(start);
            return;
        }
        var handle = PickHandle(projection, start);
        var corner = handle is null ? PickCorner(projection, start) : null;
        var selected = PartList.SelectedIndex;
        var hit = FindModelVertex(view, start);
        if (EditingMount && handle is null) return; // Picking a vertex stays available for mount placement.
        var vertex = VertexList.SelectedIndex;
        if (ActiveTool == MeshEditTool.Edge && (handle is null || e.ClickCount == 2))
        {
            if (FindTopologyHit(view, start) is not { } target) return;
            var endpoints = ClosestEdge(target, projection, start);
            if (endpoints.Length != 2) return;
            PartList.SelectedIndex = selected = target.Part;
            ChoosePoints(endpoints);
            vertex = endpoints[^1];
            if (e.ClickCount == 2)
            {
                DivideEdgeClick(this, new());
                e.Handled = true;
                return;
            }
        }
        else if (handle is null && corner is null)
        {
            int nearest = selected >= 0 && ActiveTool == MeshEditTool.Vertex
                ? FindProjectedVertex(parts[selected], projection, start) : -1;
            if (nearest >= 0) vertex = nearest;
            else if (hit is { } pick)
            {
                selected = pick.Part;
                vertex = pick.Vertex;
            }
            else return;
        }
        if (selected < 0 || vertex < 0) return;
        PartList.SelectedIndex = selected;
        if (ActiveTool == MeshEditTool.Vertex && handle is null)
        {
            if (!pointSelection.Contains(vertex)) ChooseVertex(vertex, false);
            vertex = VertexList.SelectedIndex;
        }
        VertexList.SelectedIndex = vertex;
        if (!ModelViewport.CaptureMouse()) return;
        var part = parts[selected];
        var mount = EditingMount ? SelectedAttachment : null;
        var center = mount?.Position.ToPoint() ?? ModelBuilderDocument.Transform(part,
            IsPointTool ? PointCenter(part) : ModelBuilderDocument.PivotOf(part));
        var inverse = ModelBuilderDocument.PartTransform(part);
        inverse.Invert();
        var axis = handle?.Axis ?? meshScaleAxis;
        meshDrag = new(parts, selected, vertex, start, center, inverse, Math.Max(.01, projection.Depth(center)) /
            projection.FocalLength, ActiveTool, axis, handle, projection, mount, corner);
        overlay.InvalidateVisual();
        ModelViewport.Focus();
        e.Handled = true;
    }

    private static int FindProjectedVertex(ModelBuilderPart part, DragProjection projection, Point position)
    {
        var transform = ModelBuilderDocument.PartTransform(part);
        int nearest = -1;
        double closest = MeshHandleRadius * MeshHandleRadius;
        double closestDepth = double.PositiveInfinity;
        for (int i = 0; i < part.Vertices.Length; i++)
        {
            var world = transform.Transform(part.Vertices[i].ToPoint());
            if (projection.Project(world) is not { } point) continue;
            var distance = (point - position).LengthSquared;
            var depth = projection.Depth(world);
            if (distance > closest || (distance == closest && depth >= closestDepth)) continue;
            nearest = i;
            closest = distance;
            closestDepth = depth;
        }
        return nearest;
    }

    private void MoveMeshDrag(object sender, MouseEventArgs e)
    {
        if (ModelViewport.Viewport is not { } view) return;
        var pointer = e.GetPosition(view);
        if (boxStart.HasValue)
        {
            boxEnd = pointer;
            overlay.InvalidateVisual();
            e.Handled = true;
            return;
        }
        if (meshDrag is not { } drag)
        {
            if (Projection() is { } projection)
            {
                var hover = PickHandle(projection, pointer);
                SetHotAxis(hover?.Axis);
                ModelViewport.Cursor = hover.HasValue ? Cursors.Hand : PickCorner(projection, pointer).HasValue ? Cursors.SizeAll : null;
            }
            return;
        }
        ApplyMeshDrag(drag, pointer - drag.Start, Keyboard.Modifiers);
        e.Handled = true;
    }

    private void ApplyMeshDrag(MeshDrag drag, Vector offset, ModifierKeys modifiers)
    {
        var original = drag.Original[drag.Part];
        if (!MovedPastClickThreshold(offset))
        {
            if (!ReferenceEquals(parts, drag.Original) || DragReadout.IsVisible)
            {
                parts = drag.Original;
                if (drag.Mount is not null) PreviewMount(drag.Mount.Position);
                else PreviewPart(drag, original);
                DragReadout.Visibility = Visibility.Collapsed;
            }
            return;
        }

        double precision = modifiers.HasFlag(ModifierKeys.Shift) ? .1 : 1;
        bool snap = (MeshSnap.IsChecked == true) != modifiers.HasFlag(ModifierKeys.Control);
        double Step(double value, double increment) => snap ? Math.Round(value / increment) * increment : value;
        var projection = drag.Projection;
        var move = (projection.Right * offset.X - projection.Up * offset.Y) * (drag.UnitsPerPixel * precision);
        var axis = drag.Axis switch
        {
            MeshScaleAxis.X => new Vector3D(1, 0, 0),
            MeshScaleAxis.Y => new Vector3D(0, 1, 0),
            MeshScaleAxis.Z => new Vector3D(0, 0, 1),
            _ => default
        };
        if (drag.Axis != MeshScaleAxis.All)
            axis = drag.Handle?.Direction ?? AxisBasis(original).Transform(axis);
        double grid = MeshStep.SelectedIndex switch { 0 => .001, 2 => .05, 3 => .1, 4 => .5, _ => .01 };
        if (drag.Tool == MeshEditTool.Face && selectedFace is { } face && drag.Handle is { } extrude)
        {
            // Derive every preview from the original mesh to create one cap per gesture.
            var direction = projection.ProjectVector(extrude.Direction);
            var pixel = direction.LengthSquared < .04 ? -offset.Y : Vector.Multiply(direction, offset) / direction.LengthSquared;
            var metres = Step(pixel * precision * drag.UnitsPerPixel, grid);
            var result = ModelBuilderDocument.EditMesh(original, face.Triangle, face.Weights, ModelBuilderMeshTool.ExtrudeFace,
                metres, out var updated, out _);
            parts = drag.Original;
            if (result == ModelBuilderMeshResult.Applied)
            {
                parts = drag.Original.ToArray();
                parts[drag.Part] = updated;
            }
            PreviewPart(drag, parts[drag.Part]);
            DragValue.Text = result == ModelBuilderMeshResult.Applied || metres == 0
                ? $"{ExtrudeFace.Content}  {metres:0.####} m" : MeshIssue(result);
            return;
        }
        if (drag.Axis == MeshScaleAxis.All)
            move = new(Step(move.X, grid), Step(move.Y, grid), Step(move.Z, grid));
        else
        {
            // Differentiate the perspective projection at the grab point, including off-centre parts.
            var dir = projection.ProjectVector(axis) - projection.ProjectVector(drag.Center - projection.Eye)
                * (Vector3D.DotProduct(axis, projection.Forward) / Math.Max(.01, projection.Depth(drag.Center)));
            var distance = dir.LengthSquared < .01 ? -offset.Y : Vector.Multiply(dir, offset) / dir.LengthSquared;
            move = axis * Step(distance * drag.UnitsPerPixel * precision, grid);
        }

        var part = original;
        if (drag.Tool == MeshEditTool.Scale)
        {
            double change = drag.Handle is { Line.LengthSquared: > 0 } handle
                ? Vector.Multiply(offset, handle.Line) / handle.Line.LengthSquared : (offset.X - offset.Y) / 150;
            var amount = drag.Corner is { } corner ? CornerFactor(corner, projection, offset * precision) :
                Math.Exp(Math.Clamp(change * precision, -16, 16));
            var factor = Math.Max(.001, Step(amount, .1));
            if (factor != 1)
            {
                var resized = original with { Scale = MeshDragScale(original.Scale,
                    drag.Corner.HasValue ? MeshScaleAxis.All : drag.Axis, factor) };
                part = drag.Corner is { } held ? PlacePivot(resized, held.Fixed, held.Anchor) : KeepMeshDragCenter(resized, drag);
            }
        }
        else if (drag.Tool == MeshEditTool.Rotate)
        {
            if (drag.Axis == MeshScaleAxis.All)
            {
                var x = Step(offset.X * .6 * precision, 15);
                var y = Step(offset.Y * .6 * precision, 15);
                if (x != 0 || y != 0)
                    part = KeepMeshDragCenter(original with { Rotation = MeshDragRotation(original.Rotation,
                        new Quaternion(projection.Right, y) * new Quaternion(projection.Up, x)) }, drag);
            }
            else
            {
                double degrees = drag.Handle?.Rotation(drag.Start, offset) ?? (offset.X - offset.Y) * .6;
                degrees = Step(degrees * precision, 15);
                if (degrees != 0)
                    part = KeepMeshDragCenter(original with { Rotation = MeshDragRotation(original.Rotation, new Quaternion(axis, degrees)) }, drag);
            }
        }
        else if (drag.Mount is { } mount)
        {
            PreviewMount(Moved(mount.Position, move));
            return;
        }
        else if (move.LengthSquared > 0)
        {
            if (drag.Tool == MeshEditTool.Move)
                part = original with { Translation = Moved(original.Translation, move) };
            else if (drag.Tool == MeshEditTool.Pivot)
                part = original with { Pivot = OffsetMeshPoint(ModelBuilderDocument.PivotOf(original), drag.WorldToLocal.Transform(move)) };
            else
            {
                var local = drag.WorldToLocal.Transform(move);
                part = EditPoints(original, i => OffsetMeshPoint(original.Vertices[i], local));
            }
        }
        parts = part == original ? drag.Original : drag.Original.ToArray();
        parts[drag.Part] = part;
        PreviewPart(drag, part);
    }

    private void PreviewPart(MeshDrag drag, ModelBuilderPart part)
    {
        // Only rebuild the moving mesh. Leave the other GLB parts and UV preview untouched until mouse-up.
        if (MeshVisual.Content is not Model3DGroup mesh || mesh.Children[drag.Part] is not GeometryModel3D model) return;
        var (geometry, vertices) = ModelBuilderDocument.Mesh(part);
        model.Geometry = geometry;
        hits[model] = (drag.Part, vertices);
        MarkSelection();
        var size = LocalExtents(part);
        var dimensions = new ModelBuilderPoint(size.X * part.Scale.X, size.Y * part.Scale.Y, size.Z * part.Scale.Z);
        SetVector(dimensions, DimensionX, DimensionY, DimensionZ);
        SetVector(part.Scale, ScaleX, ScaleY, ScaleZ);
        SetVector(part.Rotation, RotX, RotY, RotZ);
        SetVector(part.Translation, PosX, PosY, PosZ);
        SetVector(ModelBuilderDocument.PivotOf(part), PartPivotX, PartPivotY, PartPivotZ);
        SetVector(part.Vertices[drag.Vertex], VertexX, VertexY, VertexZ);
        var point = drag.Tool switch
        {
            MeshEditTool.Scale => dimensions,
            MeshEditTool.Rotate => part.Rotation,
            MeshEditTool.Pivot => ModelBuilderDocument.PivotOf(part),
            MeshEditTool.Vertex or MeshEditTool.Edge => PointCenter(part),
            _ => part.Translation
        };
        ShowReadout(point, drag.Tool == MeshEditTool.Rotate ? "°" : "m");
    }

    private ModelBuilderPoint? previewMount;

    private void PreviewMount(ModelBuilderPoint position)
    {
        previewMount = position;
        refreshing = true;
        SetVector(position, AttachmentPosX, AttachmentPosY, AttachmentPosZ);
        refreshing = false;
        ShowReadout(position, "m");
        overlay.InvalidateVisual();
    }

    private void ShowReadout(ModelBuilderPoint value, string unit)
    {
        DragValue.Text = $"X {value.X:0.###}   Y {value.Y:0.###}   Z {value.Z:0.###}  {unit}";
        DragReadout.Visibility = Visibility.Visible;
    }

    private static ModelBuilderPart KeepMeshDragCenter(ModelBuilderPart part, MeshDrag drag)
    {
        var center = drag.WorldToLocal.Transform(drag.Center);
        var displacement = drag.Center - ModelBuilderDocument.Transform(part, new(center.X, center.Y, center.Z));
        return part with { Translation = Moved(part.Translation, displacement) };
    }

    private static ModelBuilderPoint MeshDragScale(ModelBuilderPoint original, MeshScaleAxis axis, double factor)
    {
        if (axis == MeshScaleAxis.X) return original with { X = Math.Clamp(original.X * factor, .001, 1000) };
        if (axis == MeshScaleAxis.Y) return original with { Y = Math.Clamp(original.Y * factor, .001, 1000) };
        if (axis == MeshScaleAxis.Z) return original with { Z = Math.Clamp(original.Z * factor, .001, 1000) };
        var lower = .001 / Math.Min(original.X, Math.Min(original.Y, original.Z));
        var upper = 1000 / Math.Max(original.X, Math.Max(original.Y, original.Z));
        factor = Math.Clamp(factor, lower, upper);
        return new(original.X * factor, original.Y * factor, original.Z * factor);
    }

    private static ModelBuilderPoint MeshDragRotation(ModelBuilderPoint original, Quaternion delta)
    {
        var rotation = Matrix3D.Identity;
        rotation.Rotate(ModelBuilderDocument.Orientation(original));
        rotation.Rotate(delta);

        // PartTransform stores X, Y, Z Euler angles applied in this order to row vectors.
        const double toDegrees = 180 / Math.PI;
        double y = Math.Asin(Math.Clamp(-rotation.M13, -1, 1));
        if (Math.Abs(Math.Cos(y)) < 1e-7)
            return new(Math.Atan2(-rotation.M32, rotation.M22) * toDegrees, y * toDegrees, 0);
        return new(Math.Atan2(rotation.M23, rotation.M33) * toDegrees, y * toDegrees,
            Math.Atan2(rotation.M12, rotation.M11) * toDegrees);
    }

    private static ModelBuilderPoint Moved(ModelBuilderPoint position, Vector3D displacement) => new(
        Math.Clamp(position.X + displacement.X, -10000, 10000), Math.Clamp(position.Y + displacement.Y, -10000, 10000),
        Math.Clamp(position.Z + displacement.Z, -10000, 10000));

    private static ModelBuilderPoint OffsetMeshPoint(ModelBuilderPoint position, Vector3D displacement) => new(
        Math.Clamp(position.X + displacement.X, -1000, 1000), Math.Clamp(position.Y + displacement.Y, -1000, 1000),
        Math.Clamp(position.Z + displacement.Z, -1000, 1000));

    private void EndMeshDrag(object sender, MouseButtonEventArgs e)
    {
        if (boxStart.HasValue)
        {
            boxEnd = e.GetPosition(ModelViewport.Viewport);
            EndPointBox(true);
            e.Handled = true;
            return;
        }
        if (meshDrag is null) return;
        FinishMeshDrag(save: true);
        e.Handled = true;
    }

    private void LoseMeshDrag(object sender, MouseEventArgs e)
    {
        EndPointBox(false);
        FinishMeshDrag(save: false);
    }

    private void FinishMeshDrag(bool save)
    {
        if (meshDrag is not { } drag) return;
        var preview = parts;
        meshDrag = null;
        parts = drag.Original;
        if (ModelViewport.IsMouseCaptured) ModelViewport.ReleaseMouseCapture();
        DragReadout.Visibility = Visibility.Collapsed;
        SetHotAxis(null);
        overlay.InvalidateVisual();
        if (drag.Mount is { } mount)
        {
            previewMount = null;
            if (save) TryEdit(ApplyAttachmentFields);
            else
            {
                refreshing = true;
                SetVector(mount.Position, AttachmentPosX, AttachmentPosY, AttachmentPosZ);
                refreshing = false;
            }
            return;
        }
        var face = selectedFace;
        if (!save || ReferenceEquals(preview, parts)) Rebuild(drag.Part, drag.Vertex, points: pointSelection);
        else TryEdit(() =>
        {
            try
            {
                if (IsPointTool) CheckTriangles(drag.Original[drag.Part], preview[drag.Part]);
                Commit(preview, drag.Part, drag.Vertex);
            }
            catch { Rebuild(drag.Part, drag.Vertex, points: pointSelection); throw; }
        });
        if (drag.Tool == MeshEditTool.Face) SelectFace(face);
    }
}
