using System.Windows;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal sealed partial record ModelBuilderDocument
{
    // Match 3D hit indices even if a tiny triangle did not reach the viewport.
    internal static ModelBuilderTriangle[] UvTriangles(ModelBuilderPart part)
    {
        var triangles = TrianglesOf(part).ToArray();
        return VisibleIndices(part, triangles, WorldVertices(part)).Select(i => triangles[i]).ToArray();
    }

    private sealed record UvIsland(int[] Triangles, Rect Bounds, Vector3D Right, Vector3D Down);

    // Flat faces stay together, including extruded caps and their internal
    // diagonals. Split warped faces if their triangles no longer share a plane.
    // Keep source face IDs, corner winding and sparse local edit indices intact.
    internal static ModelBuilderPart UnwrapUv(ModelBuilderPart part)
    {
        var triangles = TrianglesOf(part).ToArray();
        var points = WorldVertices(part);
        var islands = new List<UvIsland>();
        foreach (var group in Enumerable.Range(0, triangles.Length).GroupBy(i => triangles[i].Face))
        {
            var indices = group.ToArray();
            var normal = Normal(indices[0]);
            if (indices.All(i => Vector3D.DotProduct(Normal(i), normal) > .99999)) Add(indices, normal);
            else foreach (var i in indices) Add([i], Normal(i));
        }

        Vector3D Normal(int index)
        {
            var n = TriangleNormal(points, triangles[index]);
            if (n.LengthSquared < 1e-28) throw new System.IO.InvalidDataException("A triangle has no usable surface.");
            n.Normalize();
            return n;
        }

        void Add(int[] indices, Vector3D normal)
        {
            var up = Math.Abs(normal.Y) > .99 ? new Vector3D(0, 0, -1) : new Vector3D(0, 1, 0);
            var right = Vector3D.CrossProduct(up, normal);
            right.Normalize();
            var down = Vector3D.CrossProduct(right, normal);
            var bounds = Rect.Empty;
            foreach (int i in indices)
                for (int j = 0; j < 3; j++) bounds.Union(Project(triangles[i].Corner(j), right, down));
            islands.Add(new(indices, bounds, right, down));
        }

        Point Project(ModelBuilderCorner corner, Vector3D right, Vector3D down)
        {
            var p = (Vector3D)points[corner.Vertex];
            return new(Vector3D.DotProduct(p, right), Vector3D.DotProduct(p, down));
        }

        // Try several shelf widths. Use one scale for the entire atlas, so the
        // same real-world distance gets the same pixel density on every island.
        var sorted = islands.OrderByDescending(g => g.Bounds.Height).ThenByDescending(g => g.Bounds.Width).ToArray();
        double edge = Math.Sqrt(sorted.Sum(g => g.Bounds.Width * g.Bounds.Height));
        double gap = edge * Math.Min(.012, .075 / Math.Sqrt(sorted.Length));
        var origin = new Point[sorted.Length];
        double best = double.PositiveInfinity;
        foreach (double ratio in new[] { .8, 1, 1.15, 1.3, 1.5, 1.8 })
        {
            double limit = Math.Max(sorted.Max(g => g.Bounds.Width) + 2 * gap, edge * ratio);
            var positions = new Point[sorted.Length];
            double x = gap, y = gap, rowHeight = 0, width = 0;
            for (int i = 0; i < sorted.Length; i++)
            {
                var cell = sorted[i].Bounds;
                if (x > gap && x + cell.Width + gap > limit)
                {
                    x = gap;
                    y += rowHeight + gap;
                    rowHeight = 0;
                }
                positions[i] = new(x, y);
                rowHeight = Math.Max(rowHeight, cell.Height);
                x += cell.Width + gap;
                width = Math.Max(x, width);
            }
            double height = y + rowHeight + gap;
            double size = Math.Max(width, height);
            if (size >= best) continue;
            best = size;
            var center = new Vector((size - width) / 2, (size - height) / 2);
            for (int i = 0; i < origin.Length; i++) origin[i] = positions[i] + center;
        }
        for (int i = 0; i < sorted.Length; i++)
        {
            var island = sorted[i];
            ModelBuilderCorner Map(ModelBuilderCorner c)
            {
                Point p = origin[i] + (Project(c, island.Right, island.Down) - island.Bounds.Location);
                return c with { Uv = ClampUv(p.X / best, p.Y / best, false) };
            }
            foreach (int index in island.Triangles)
            {
                var t = triangles[index];
                triangles[index] = new(t.Face, Map(t.A), Map(t.B), Map(t.C));
            }
        }
        return part with { Topology = triangles, UvScale = new(1, 1), UvOffset = default };
    }

    // Orthogonal view projection for a decal. Do not silently flatten edge-on
    // triangles to a line. The caller can rotate and try a different view.
    internal static ModelBuilderPart? ProjectUv(ModelBuilderPart part, int face, Vector3D right, Vector3D up)
    {
        var points = WorldVertices(part);
        var triangles = TrianglesOf(part).Where(t => t.Face == face).ToArray();
        if (triangles.Length == 0) return null;
        Point Project(ModelBuilderCorner c) => new(Vector3D.DotProduct((Vector3D)points[c.Vertex], right),
            -Vector3D.DotProduct((Vector3D)points[c.Vertex], up));
        var bounds = Rect.Empty;
        foreach (var t in triangles)
        {
            var a = Project(t.A);
            var b = Project(t.B);
            var c = Project(t.C);
            if (Math.Abs(Vector.CrossProduct(b - a, c - a)) < 1e-12) return null;
            bounds.Union(a);
            bounds.Union(b);
            bounds.Union(c);
        }
        var center = new Point(bounds.X + bounds.Width / 2, bounds.Y + bounds.Height / 2);
        double scale = .96 / Math.Max(bounds.Width, bounds.Height);
        return ChangeUv(part, face, c =>
        {
            var uv = (Project(c) - center) * scale;
            return new(.5 + uv.X, .5 + uv.Y);
        });
    }

    internal static ModelBuilderPart TransformUv(ModelBuilderPart part, int face, Vector shift,
        double scale = 1, bool rotate = false, bool mirror = false)
    {
        var box = Rect.Empty;
        foreach (var t in TrianglesOf(part).Where(t => t.Face == face))
            for (int j = 0; j < 3; j++) box.Union(new Point(t.Corner(j).Uv.U, t.Corner(j).Uv.V));
        if (box.IsEmpty || !(scale > 0) || !double.IsFinite(scale)) return part;
        double w = rotate ? box.Height : box.Width, h = rotate ? box.Width : box.Height;
        double span = Math.Max(w, h);
        if (span < 1e-12) return part;
        scale = Math.Clamp(scale, .001 / span, 1 / span);
        double cx = box.X + box.Width / 2, cy = box.Y + box.Height / 2;
        double halfW = Math.Min(.5, w * scale / 2), halfH = Math.Min(.5, h * scale / 2);
        // Constrain the face as a whole; clipping each corner separately would distort the texture.
        double x = Math.Clamp(cx + shift.X, halfW, 1 - halfW);
        double y = Math.Clamp(cy + shift.Y, halfH, 1 - halfH);
        return ChangeUv(part, face, c =>
        {
            var du = c.Uv.U - cx;
            var dv = c.Uv.V - cy;
            if (mirror) du = -du;
            if (rotate) (du, dv) = (-dv, du);
            return ClampUv(x + du * scale, y + dv * scale, false);
        });
    }

    private static ModelBuilderPart ChangeUv(ModelBuilderPart part, int face, Func<ModelBuilderCorner, ModelBuilderUv> map)
    {
        var triangles = TrianglesOf(part).ToArray();
        ModelBuilderCorner Map(ModelBuilderCorner c) => c with { Uv = map(c) };
        bool changed = false;
        for (int i = 0; i < triangles.Length; i++)
        {
            var t = triangles[i];
            if (t.Face != face) continue;
            triangles[i] = new(t.Face, Map(t.A), Map(t.B), Map(t.C));
            changed |= triangles[i] != t;
        }
        return changed ? part with { Topology = triangles } : part;
    }
}
