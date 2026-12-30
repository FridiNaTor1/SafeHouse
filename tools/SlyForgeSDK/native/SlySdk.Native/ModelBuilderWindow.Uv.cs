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
    private bool UvOpen => UvPane.Visibility == Visibility.Visible;
    private const double UvSize = 400;
    private ModelBuilderTriangle[] uvTriangles = [];
    private int uvFace;
    private sealed record UvDrag(ModelBuilderPart Source, ModelBuilderPart Start, int Face, Point Origin);
    private UvDrag? uvDrag;
    private ModelBuilderPart? draggedUv;
    private sealed record SurfacePreview(GeometryModel3D Target, Geometry3D Geometry, Material Material);
    private SurfacePreview? surfacePreview;

    private static bool ValidUvSettings(ModelBuilderPart p) =>
        p.UvScale.U is >= .001 and <= 64 && p.UvScale.V is >= .001 and <= 64 &&
        Math.Abs(p.UvOffset.U) <= 64 && Math.Abs(p.UvOffset.V) <= 64;

    private void InitializeUv()
    {
        UvMode.ToolTip = T("UV-editor openen of sluiten · U", "Toggle UV editor · U");
        UvClose.ToolTip = T("Terug naar 3D · U", "Back to 3D · U");
        OpenUv.Content = T("Open UV-editor · U", "Open UV editor · U");
        UvUnwrap.Content = T("Uitvouwen", "Unwrap");
        UvUnwrap.ToolTip = T("Verdeel alle vlakken van dit onderdeel over de textuur. Herstel schaal en verschuiving.",
            "Pack all faces of this part into the texture. Reset scale and offset.");
        UvProject.Content = T("Projecteer", "Project");
        UvProject.ToolTip = T("Projecteer het gekozen vlak vanuit de huidige camerahoek.",
            "Project the selected face from the current camera angle.");
        UvShrink.ToolTip = T("UV-vlak verkleinen", "Shrink UV face");
        UvGrow.ToolTip = T("UV-vlak vergroten", "Enlarge UV face");
        UvTurn.ToolTip = T("UV-vlak 90° draaien", "Rotate UV face 90°");
        UvMirror.Content = T("Spiegel", "Mirror");
        UvMirror.ToolTip = T("UV-vlak horizontaal spiegelen", "Mirror UV face horizontally");
        UvChecker.Content = T("Raster", "Grid");
        UvChecker.ToolTip = T("Toon een testraster in 3D en UV. Dit verandert het materiaal niet.",
            "Preview a grid in 3D and UV. This keeps the material unchanged.");
        UvAtlas.ToolTip = T("Klik op een vlak en sleep. Schaal met het wiel. Shift+klik wisselt overlappende vlakken.",
            "Click a face and drag. Scroll to scale. Shift-click cycles overlapping faces.");
        AutomationProperties.SetName(UvAtlas, T("UV-vlakken", "UV faces"));
        AutomationProperties.SetAcceleratorKey(UvMode, "U");
        foreach (var b in new[] { UvMode, UvClose, UvShrink, UvGrow, UvTurn })
            AutomationProperties.SetName(b, (string)b.ToolTip);
    }

    private void ToggleUvClick(object sender, RoutedEventArgs e) => SetUvOpen(!UvOpen);

    private void SetUvOpen(bool open)
    {
        if (open && SelectedPart is null) return;
        if (open && MaterialFields.Visibility != Visibility.Visible)
        {
            SetMeshTool(MeshEditTool.Select);
            SetInspectorTab("surface");
        }
        if (!open)
        {
            EndUvDrag(false);
            UvAtlas.Source = null;
            uvTriangles = [];
        }
        UvPane.Visibility = open ? Visibility.Visible : Visibility.Collapsed;
        UvThumbnail.Visibility = open ? Visibility.Collapsed : Visibility.Visible;
        OpenUv.Content = open ? T("Sluit UV-editor · U", "Close UV editor · U") : T("Open UV-editor · U", "Open UV editor · U");
        SetModeButton(UvMode, open);
        UvMode.Foreground = (Brush)FindResource(open ? "Warning" : "Text");
        LayoutUv();
        UpdateSurfacePreview();
        overlay.InvalidateVisual();
        ShowMeshToolHint();
    }

    private void ResizeModelPanes(object sender, SizeChangedEventArgs e) => LayoutUv();

    private void LayoutUv()
    {
        if (UvPane is null) return;
        double width = ModelPanes.ActualWidth;
        // On a narrow window the UV editor covers the viewport, with its own
        // close action. Keep the 3D camera and projection available underneath.
        bool split = UvOpen && width >= 585;
        UvColumn.Width = new GridLength(split ? Math.Clamp(width * .43, 265, 530) : 0);
        Grid.SetColumn(UvPane, split ? 1 : 0);
    }

    private void UvCheckerClick(object sender, RoutedEventArgs e) => UpdateSurfacePreview();

    private void RestoreSurfacePreview()
    {
        if (surfacePreview is not { } old) return;
        // Isolation temporarily nulls geometry. Never make a hidden part reappear.
        if (old.Target.Geometry != null) old.Target.Geometry = old.Geometry;
        old.Target.Material = old.Target.BackMaterial = old.Material;
        surfacePreview = null;
    }

    private void PreviewSurface(ModelBuilderPart draft)
    {
        RestoreSurfacePreview();
        int index = PartList.SelectedIndex;
        if (MeshVisual.Content is not Model3DGroup mesh || (uint)index >= mesh.Children.Count || mesh.Children[index] is not GeometryModel3D { Geometry: MeshGeometry3D geom } target) return;
        bool grid = UvOpen && UvChecker.IsChecked == true;
        if (grid || draft != SelectedPart)
        {
            surfacePreview = new(target, geom, target.Material);
            if (draft.Topology != SelectedPart?.Topology || draft.UvOffset != SelectedPart?.UvOffset || draft.UvScale != SelectedPart?.UvScale)
                target.Geometry = ModelBuilderDocument.Mesh(draft).Geometry;
            target.Material = target.BackMaterial = new DiffuseMaterial(grid ? CheckerBrush(1, 1, 0, 0) : SelectBrush(draft));
        }
        if (UvOpen) DrawUvAtlas(draft, grid);
    }

    private static DrawingBrush CheckerBrush(double width, double height, double left, double top)
    {
        var squares = new DrawingGroup();
        using (var dc = squares.Open())
        {
            dc.DrawRectangle(ColorBrush(0xa6, 0xba, 0xe7), null, new Rect(0, 0, 2, 2));
            dc.DrawRectangle(ColorBrush(0x31, 0x43, 0x6f), null, new Rect(0, 0, 1, 1));
            dc.DrawRectangle(ColorBrush(0x31, 0x43, 0x6f), null, new Rect(1, 1, 1, 1));
        }
        var brush = new DrawingBrush(squares)
        {
            TileMode = TileMode.Tile, Stretch = Stretch.Fill, ViewportUnits = BrushMappingMode.Absolute,
            Viewport = new Rect(left, top, width / 4, height / 4)
        };
        brush.Freeze();
        return brush;
    }

    private void DrawUvAtlas(ModelBuilderPart draft, bool grid)
    {
        uvTriangles = ModelBuilderDocument.UvTriangles(draft);
        if (uvTriangles.Length == 0) { UvAtlas.Source = null; return; }
        if (selectedFace is not { } pick || pick.Part != PartList.SelectedIndex || (uint)pick.Triangle >= uvTriangles.Length)
            PickUvTriangle(0);
        int face = uvFace = uvTriangles[selectedFace!.Value.Triangle].Face;
        UvTitle.Text = T($"UV · vlak {face + 1}", $"UV · face {face + 1}");
        var image = new DrawingGroup { ClipGeometry = new RectangleGeometry(new Rect(0, 0, UvSize, UvSize)) };
        using (var dc = image.Open())
        {
            double w = UvSize / draft.UvScale.U, h = UvSize / draft.UvScale.V;
            double x = -w * draft.UvOffset.U, y = -h * draft.UvOffset.V;
            Brush background = grid ? CheckerBrush(w, h, x, y)
                : draft.Png is { } png ? new ImageBrush(ReadTexture(png).Surface(ModelBuilderDocument.ReadColor(draft.Hex)))
                {
                    ViewportUnits = BrushMappingMode.Absolute, TileMode = TileMode.Tile, Stretch = Stretch.Fill, Viewport = new Rect(x, y, w, h)
                } : new SolidColorBrush(ModelBuilderDocument.ReadColor(draft.Hex));
            dc.DrawRectangle(background, null, new Rect(0, 0, UvSize, UvSize));
            var wire = new StreamGeometry();
            var filled = new StreamGeometry();
            static Point PointFor(ModelBuilderCorner c) => new(c.Uv.U * UvSize, c.Uv.V * UvSize);
            using (var lines = wire.Open())
            using (var selection = filled.Open())
            {
                foreach (var t in uvTriangles)
                {
                    var path = t.Face == face ? selection : lines;
                    path.BeginFigure(PointFor(t.A), t.Face == face, true);
                    path.LineTo(PointFor(t.B), true, false);
                    path.LineTo(PointFor(t.C), true, false);
                }
            }
            static Pen Outline(Brush color, double width) => new(color, width) { LineJoin = PenLineJoin.Round };
            dc.DrawGeometry(null, Outline(HandleOutline, 3.2), wire);
            dc.DrawGeometry(null, Outline(ColorBrush(0xdb, 0xe2, 0xff), 1.4), wire);
            dc.DrawGeometry(null, Outline(HandleOutline, 4), filled);
            dc.DrawGeometry(FaceTint, Outline(HotHandle, 2.4), filled);
        }
        var result = new DrawingImage(image);
        result.Freeze();
        UvAtlas.Source = result;
    }

    private void PickUvTriangle(int index) =>
        SelectFace(new TopologyHit(PartList.SelectedIndex, index, new(1d / 3, 1d / 3, 1d / 3)));

    private void UnwrapUvClick(object sender, RoutedEventArgs e) => EditUv(ModelBuilderDocument.UnwrapUv);

    private void ProjectUvClick(object sender, RoutedEventArgs e) => EditUv(part =>
    {
        if (Projection() is not { } camera) return part;
        return ModelBuilderDocument.ProjectUv(part, uvFace, camera.Right, camera.Up)
            ?? throw new InvalidDataException(T("Draai de camera zodat je dit vlak van voren ziet.",
                "Orbit the camera to face the selected surface."));
    });

    private void TransformUvClick(object sender, RoutedEventArgs e) => EditUv(part =>
        ModelBuilderDocument.TransformUv(part, uvFace, default, sender == UvShrink ? .8 : sender == UvGrow ? 1.25 : 1,
            rotate: sender == UvTurn, mirror: sender == UvMirror));

    private void EditUv(Func<ModelBuilderPart, ModelBuilderPart> change) => TryEdit(() =>
    {
        if (SelectedPart is null || !ApplySurface.IsEnabled) return;
        var hit = selectedFace;
        EditPart(part => change(WithSurface(part)));
        if (hit is not null) SelectFace(hit);
        UpdateSurfacePreview();
    });

    private void UvWheel(object sender, MouseWheelEventArgs e)
    {
        if (uvDrag == null && e.Delta != 0)
            EditUv(part => ModelBuilderDocument.TransformUv(part, uvFace, default, e.Delta > 0 ? 1.1 : 1 / 1.1));
        e.Handled = true;
    }

    private Point AtlasPoint(MouseEventArgs e)
    {
        var p = e.GetPosition(UvAtlas);
        double size = Math.Max(1, Math.Min(UvAtlas.ActualWidth, UvAtlas.ActualHeight));
        return new((p.X - (UvAtlas.ActualWidth - size) / 2) / size, (p.Y - (UvAtlas.ActualHeight - size) / 2) / size);
    }

    private static bool InsideUv(ModelBuilderTriangle triangle, Point point)
    {
        static Point ToPoint(ModelBuilderCorner c) => new(c.Uv.U, c.Uv.V);
        var a = ToPoint(triangle.A);
        var b = ToPoint(triangle.B);
        var c = ToPoint(triangle.C);
        double area = Vector.CrossProduct(b - a, c - a);
        if (Math.Abs(area) < 1e-14) return false;
        double u = Vector.CrossProduct(point - a, c - a) / area;
        double v = Vector.CrossProduct(b - a, point - a) / area;
        return u >= -1e-8 && v >= -1e-8 && u + v <= 1 + 1e-8;
    }

    private void UvPress(object sender, MouseButtonEventArgs e) => TryEdit(() =>
    {
        if (SelectedPart is not { } part || uvDrag is not null || !ApplySurface.IsEnabled) return;
        var p = AtlasPoint(e);
        var faces = Enumerable.Range(0, uvTriangles.Length).Where(i => InsideUv(uvTriangles[i], p))
            .DistinctBy(i => uvTriangles[i].Face).ToArray();
        if (faces.Length == 0) return;
        int previous = Array.FindIndex(faces, i => uvTriangles[i].Face == uvFace);
        int next = previous < 0 ? 0 : Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) ? (previous + 1) % faces.Length : previous;
        PickUvTriangle(faces[next]);
        var draft = WithSurface(part);
        if (!ValidUvSettings(draft)) return;
        UpdateSurfacePreview();
        UvAtlas.Focus();
        if (UvAtlas.CaptureMouse()) uvDrag = new(part, draft, uvFace, p);
        e.Handled = true;
    });

    private void UvMove(object sender, MouseEventArgs e)
    {
        if (uvDrag is not { } drag || !ReferenceEquals(drag.Source, SelectedPart)) return;
        var offset = AtlasPoint(e) - drag.Origin;
        draggedUv = ModelBuilderDocument.TransformUv(drag.Start, drag.Face, offset);
        PreviewSurface(draggedUv);
        e.Handled = true;
    }

    private void UvRelease(object sender, MouseButtonEventArgs e)
    {
        if (uvDrag is null) return;
        EndUvDrag(true);
        e.Handled = true;
    }

    private void UvLostCapture(object sender, MouseEventArgs e) => EndUvDrag(false);

    private void EndUvDrag(bool save)
    {
        if (uvDrag is not { } drag) return;
        var next = draggedUv;
        uvDrag = null;
        draggedUv = null;
        if (UvAtlas.IsMouseCaptured) UvAtlas.ReleaseMouseCapture();
        if (save && next is not null && ReferenceEquals(drag.Source, SelectedPart)) EditUv(_ => next);
        else UpdateSurfacePreview();
    }
}
