using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal static class UvPreview
{
    private const int CanvasSize = 180;
    private const int TriangleLimit = 20_000;

    internal static DrawingImage? Create(IEnumerable<GltfModels.Part> parts, BitmapSource? albedo, out bool truncated,
        Matrix? coordinates = null)
    {
        int count = 0;
        var wire = new StreamGeometry();
        using (var path = wire.Open())
        {
            foreach (var part in parts)
            {
                var geometry = part.Geometry;
                var uv = geometry.TextureCoordinates;
                if (uv.Count == 0 || uv.Count != geometry.Positions.Count) continue;

                var indices = geometry.TriangleIndices;
                for (int offset = 0; offset + 2 < indices.Count && count <= TriangleLimit; offset += 3)
                {
                    if (!Project(uv[indices[offset]], out var a) || !Project(uv[indices[offset + 1]], out var b)
                        || !Project(uv[indices[offset + 2]], out var c)) continue;
                    if (++count > TriangleLimit) break;
                    path.BeginFigure(a, isFilled: false, isClosed: true);
                    path.LineTo(b, isStroked: true, isSmoothJoin: false);
                    path.LineTo(c, isStroked: true, isSmoothJoin: false);
                }
                if (count > TriangleLimit) break;
            }
        }
        truncated = count > TriangleLimit;
        if (count == 0) return null;

        var area = new RectangleGeometry(new Rect(0, 0, CanvasSize, CanvasSize));
        var drawing = new DrawingGroup { ClipGeometry = area };
        drawing.Children.Add(new GeometryDrawing(new SolidColorBrush(Color.FromRgb(22, 23, 33)), null, area));
        if (albedo is not null)
            drawing.Children.Add(new ImageDrawing(albedo, new Rect(0, 0, CanvasSize, CanvasSize)));
        drawing.Children.Add(new GeometryDrawing(null, new Pen(new SolidColorBrush(Color.FromRgb(20, 16, 29)), 1.6), wire));
        drawing.Children.Add(new GeometryDrawing(null, new Pen(new SolidColorBrush(Color.FromRgb(218, 198, 250)), 0.7), wire));
        var image = new DrawingImage(drawing);
        image.Freeze();
        return image;

        bool Project(Point uv, out Point point) => Scale(coordinates?.Transform(uv) ?? uv, out point);
    }

    private static bool Scale(Point uv, out Point point)
    {
        point = new Point(Math.Clamp(uv.X, -16, 16) * CanvasSize, Math.Clamp(uv.Y, -16, 16) * CanvasSize);
        return double.IsFinite(uv.X) && double.IsFinite(uv.Y);
    }
}
