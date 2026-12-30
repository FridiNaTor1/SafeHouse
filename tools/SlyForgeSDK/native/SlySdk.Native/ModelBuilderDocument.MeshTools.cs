using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal enum ModelBuilderMeshTool { AddVertex, SplitEdge, ExtrudeFace, InsetFace, FlipNormals, MirrorX, MirrorY, MirrorZ }
internal enum ModelBuilderMeshResult { Applied, StaleTriangle, AtVertex, Limit, Degenerate, InvalidAmount, NonPlanar }

internal sealed partial record ModelBuilderDocument
{
    // Match Mesh() exactly. A hit index counts only triangles that survive the renderer's area threshold.
    private static Point3D[] WorldVertices(ModelBuilderPart part)
    {
        var transform = PartTransform(part);
        return part.Vertices.Select(p => transform.Transform(p.ToPoint())).ToArray();
    }

    private static int[] VisibleIndices(ModelBuilderPart part, ModelBuilderTriangle[] triangles, Point3D[] points) =>
        Enumerable.Range(0, triangles.Length)
            .Where(i => TriangleNormal(points, triangles[i]).LengthSquared >= RenderThreshold(part)).ToArray();

    internal static int[] VisibleFaceTriangles(ModelBuilderPart part, int visibleTriangle)
    {
        var triangles = TrianglesOf(part).ToArray();
        var visible = VisibleIndices(part, triangles, WorldVertices(part));
        if ((uint)visibleTriangle >= visible.Length) return [];
        int face = triangles[visible[visibleTriangle]].Face;
        return Enumerable.Range(0, visible.Length).Where(i => triangles[visible[i]].Face == face).ToArray();
    }

    // Work on new arrays throughout. A rejected edit must never dirty the original or its undo snapshot.
    internal static ModelBuilderMeshResult EditMesh(ModelBuilderPart part, int visibleTriangle, ModelBuilderPoint weights,
        ModelBuilderMeshTool tool, double amount, out ModelBuilderPart updated, out int selectedVertex)
    {
        updated = part;
        selectedVertex = -1;
        var triangles = TrianglesOf(part).ToArray();
        var points = WorldVertices(part);
        ModelBuilderPart candidate;
        int selection = -1;
        if (tool is ModelBuilderMeshTool.FlipNormals or ModelBuilderMeshTool.MirrorX
            or ModelBuilderMeshTool.MirrorY or ModelBuilderMeshTool.MirrorZ)
        {
            var pivot = PivotOf(part);
            var vertices = part.Vertices.Select(p => tool switch
            {
                ModelBuilderMeshTool.MirrorX => p with { X = 2 * pivot.X - p.X },
                ModelBuilderMeshTool.MirrorY => p with { Y = 2 * pivot.Y - p.Y },
                ModelBuilderMeshTool.MirrorZ => p with { Z = 2 * pivot.Z - p.Z },
                _ => p
            }).ToArray();
            // Reflections invert orientation. Swap the complete corners to keep UV seams attached.
            candidate = part with { Vertices = vertices,
                Topology = triangles.Select(t => t with { B = t.C, C = t.B }).ToArray() };
        }
        else
        {
            var visible = VisibleIndices(part, triangles, points);
            if ((uint)visibleTriangle >= visible.Length) return ModelBuilderMeshResult.StaleTriangle;
            int hit = visible[visibleTriangle];
            if (!TryWeights(weights, out var w)) return ModelBuilderMeshResult.StaleTriangle;
            var result = tool switch
            {
                ModelBuilderMeshTool.AddVertex or ModelBuilderMeshTool.SplitEdge =>
                    DivideTriangle(part, triangles, points, hit, w, tool == ModelBuilderMeshTool.SplitEdge, out candidate, out selection),
                ModelBuilderMeshTool.ExtrudeFace or ModelBuilderMeshTool.InsetFace =>
                    ExtendFace(part, triangles, points, hit, w, tool == ModelBuilderMeshTool.InsetFace, amount, out candidate, out selection),
                _ => throw new ArgumentOutOfRangeException(nameof(tool))
            };
            if (result != ModelBuilderMeshResult.Applied) return result;
        }

        if (candidate.Vertices.Any(p => !(Math.Abs(p.X) <= 1000 && Math.Abs(p.Y) <= 1000 && Math.Abs(p.Z) <= 1000)))
            return ModelBuilderMeshResult.Limit;
        if (!ValidTopology(candidate, Templates[part.Shape].Points.Length)) return ModelBuilderMeshResult.Degenerate;
        var editedPoints = WorldVertices(candidate);
        if (candidate.Topology!.Any(t => TriangleNormal(editedPoints, t).LengthSquared < RenderThreshold(candidate)))
            return ModelBuilderMeshResult.Degenerate;
        updated = candidate;
        selectedVertex = selection;
        return ModelBuilderMeshResult.Applied;
    }

    private static ModelBuilderMeshResult DivideTriangle(ModelBuilderPart part, ModelBuilderTriangle[] triangles,
        Point3D[] points, int hit, double[] w, bool midpoint, out ModelBuilderPart updated, out int selected)
    {
        updated = part;
        selected = part.Vertices.Length;
        if (selected >= MaxCustomPartVertices) return ModelBuilderMeshResult.Limit;
        var t = triangles[hit];
        if (midpoint)
        {
            var a = points[t.A.Vertex];
            var pick = a + w[1] * (points[t.B.Vertex] - a) + w[2] * (points[t.C.Vertex] - a);
            double best = double.PositiveInfinity;
            for (int i = 0; i < 3; i++)
            {
                var start = points[t.Corner(i).Vertex];
                var edge = points[t.Corner((i + 1) % 3).Vertex] - start;
                var closest = start + edge * Math.Clamp(Vector3D.DotProduct(pick - start, edge) / edge.LengthSquared, 0, 1);
                var distance = (pick - closest).LengthSquared;
                if (distance >= best) continue;
                best = distance;
                w[i] = w[(i + 1) % 3] = .5;
                w[(i + 2) % 3] = 0;
            }
        }
        return InsertVertex(part, triangles, points, hit, w, false, out updated) switch
        {
            ModelBuilderVertexResult.Added => ModelBuilderMeshResult.Applied,
            ModelBuilderVertexResult.AtVertex => ModelBuilderMeshResult.AtVertex,
            _ => ModelBuilderMeshResult.Degenerate
        };
    }

    private static ModelBuilderMeshResult ExtendFace(ModelBuilderPart part, ModelBuilderTriangle[] triangles,
        Point3D[] points, int hit, double[] w, bool inset, double amount, out ModelBuilderPart updated, out int selected)
    {
        updated = part;
        selected = -1;
        if (!double.IsFinite(amount) || amount == 0 || (inset && (amount < 0 || amount >= 1)))
            return ModelBuilderMeshResult.InvalidAmount;
        var source = triangles[hit];
        var normal = TriangleNormal(points, source);
        normal.Normalize();

        // A face can contain triangulation diagonals and previously inserted internal points.
        // Only boundary edges get side walls. Internal vertices move with the cap.
        var boundary = new Dictionary<(int A, int B), (ModelBuilderCorner A, ModelBuilderCorner B)>();
        var vertices = new HashSet<int>();
        var center = new Vector3D();
        double total = 0, u = 0, v = 0;
        foreach (var t in triangles)
        {
            if (t.Face != source.Face) continue;
            var cross = TriangleNormal(points, t);
            double area = cross.Length;
            if (area * area < RenderThreshold(part)) return ModelBuilderMeshResult.Degenerate;
            if (Vector3D.DotProduct(cross, normal) < area * (1 - 1e-8)) return ModelBuilderMeshResult.NonPlanar;
            total += area;
            for (int i = 0; i < 3; i++)
            {
                var a = t.Corner(i);
                var b = t.Corner((i + 1) % 3);
                vertices.Add(a.Vertex);
                if (!boundary.Remove((b.Vertex, a.Vertex))) boundary.Add((a.Vertex, b.Vertex), (a, b));
                center += (Vector3D)points[a.Vertex] * (area / 3);
                u += a.Uv.U * (area / 3);
                v += a.Uv.V * (area / 3);
            }
        }
        if (boundary.Count < 3) return ModelBuilderMeshResult.Degenerate;
        if (part.Vertices.Length + boundary.Count > MaxCustomPartVertices ||
            triangles.Length + boundary.Count * 2 > MaxCustomPartTriangles) return ModelBuilderMeshResult.Limit;
        var centroid = (Point3D)(center / total);
        u /= total;
        v /= total;
        var rim = boundary.Keys.Select(e => e.A).ToHashSet();
        if (rim.Count != boundary.Count) return ModelBuilderMeshResult.Degenerate;
        if (inset)
        {
            // Moving towards a center outside an edge would fold the rim over the new face.
            foreach (var edge in boundary.Keys)
            {
                var cross = Vector3D.CrossProduct(points[edge.B] - points[edge.A], centroid - points[edge.A]);
                if (Vector3D.DotProduct(cross, normal) <= 0) return ModelBuilderMeshResult.Degenerate;
            }
        }
        var result = new List<ModelBuilderPoint>(part.Vertices);
        var remap = new Dictionary<int, int>();
        var inverse = PartTransform(part);
        inverse.Invert();
        foreach (int i in vertices)
        {
            // Extrusion distances are in model metres, including on rotated, non-uniformly scaled parts.
            var delta = inverse.Transform((inset ? centroid - points[i] : normal) * amount);
            var position = part.Vertices[i].ToPoint() + delta;
            var point = new ModelBuilderPoint(position.X, position.Y, position.Z);
            remap[i] = rim.Contains(i) ? result.Count : i;
            if (remap[i] == i) result[i] = point;
            else result.Add(point);
        }
        ModelBuilderCorner Cap(ModelBuilderCorner c) => new(remap[c.Vertex], inset
            ? ClampUv(c.Uv.U + amount * (u - c.Uv.U), c.Uv.V + amount * (v - c.Uv.V), part.TiledUv)
            : c.Uv);
        var output = new List<ModelBuilderTriangle>(triangles.Length + boundary.Count * 2);
        foreach (var t in triangles)
            output.Add(t.Face == source.Face ? new(t.Face, Cap(t.A), Cap(t.B), Cap(t.C)) : t);
        int face = triangles.Max(t => t.Face) + 1;
        foreach (var (a, b) in boundary.Values)
        {
            var bottomA = inset ? a : new ModelBuilderCorner(a.Vertex, new(0, 1));
            var bottomB = inset ? b : new ModelBuilderCorner(b.Vertex, new(1, 1));
            var topA = inset ? Cap(a) : new ModelBuilderCorner(remap[a.Vertex], new(0, 0));
            var topB = inset ? Cap(b) : new ModelBuilderCorner(remap[b.Vertex], new(1, 0));
            output.Add(new(face, bottomA, bottomB, topB));
            output.Add(new(face, bottomA, topB, topA));
            face++;
        }
        selected = remap[source.Corner(Array.IndexOf(w, w.Max())).Vertex];
        updated = part with { Vertices = result.ToArray(), Topology = output.ToArray() };
        return ModelBuilderMeshResult.Applied;
    }
}
