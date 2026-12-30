using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal readonly record struct ModelBuilderCorner(int Vertex, ModelBuilderUv Uv);

internal readonly record struct ModelBuilderTriangle(int Face, ModelBuilderCorner A, ModelBuilderCorner B, ModelBuilderCorner C)
{
    internal ModelBuilderCorner Corner(int index) => index switch { 0 => A, 1 => B, _ => C };
}

internal enum ModelBuilderVertexResult { Added, NotABox, StaleTriangle, AtVertex, AtBoundary, Limit, Degenerate }

internal sealed partial record ModelBuilderDocument
{
    private const int MaxCustomPartVertices = 2048;
    private const int MaxCustomPartTriangles = 4096;
    private const int MaxCustomModelTriangles = 32768;
    private static double RenderThreshold(ModelBuilderPart part) => part.ImportedMesh ? 1e-28 : 1e-14;
    private const double EdgeTolerance = 1e-6;

    private static IEnumerable<ModelBuilderTriangle> TrianglesOf(ModelBuilderPart part) =>
        part.Topology ?? DefaultTriangles(part.Shape);

    private static IEnumerable<ModelBuilderTriangle> DefaultTriangles(ModelBuilderShape shape)
    {
        var faces = Templates[shape].Faces;
        for (int faceIndex = 0; faceIndex < faces.Length; faceIndex++)
        {
            var face = faces[faceIndex];
            for (int i = 1; i < face.Length - 1; i++)
                yield return new(faceIndex, Corner(0), Corner(i), Corner(i + 1));

            ModelBuilderCorner Corner(int index)
            {
                var uv = FaceUv(face.Length, index);
                return new(face[index], new(uv.X, uv.Y));
            }
        }
    }

    private static bool ValidTopology(ModelBuilderPart part, int baseVertices)
    {
        bool freeMesh = part.LocalReference is not null || part.ImportedMesh;
        if (part.Topology is not { } topology) return !freeMesh && part.Vertices.Length == baseVertices;
        if (part.Vertices.Length < (freeMesh ? 3 : baseVertices) || part.Vertices.Length > MaxCustomPartVertices
            || topology.Length is 0 or > MaxCustomPartTriangles)
            return false;

        var points = part.Vertices.Select(point => point.ToPoint()).ToArray();
        var used = new bool[points.Length];
        var edges = new HashSet<(int A, int B)>();
        foreach (var t in topology)
        {
            if (t.Face < 0 || t.Face >= topology.Length || !ValidCorner(t.A) || !ValidCorner(t.B) || !ValidCorner(t.C)
                || !(TriangleNormal(points, t).LengthSquared > 1e-28)) return false;
            used[t.A.Vertex] = used[t.B.Vertex] = used[t.C.Vertex] = true;
            // An imported material may span disconnected surfaces or share a seam
            // with another part. Only constructed primitives have a known rim.
            if (freeMesh) continue;
            if (!edges.Add((t.A.Vertex, t.B.Vertex)) || !edges.Add((t.B.Vertex, t.C.Vertex))
                || !edges.Add((t.C.Vertex, t.A.Vertex))) return false;
        }
        if (freeMesh) return !used.Contains(false);
        // Every interior edge must have exactly one oppositely wound partner.
        // Plane edits keep an open rim. All other primitives stay closed.
        int boundary = edges.Count(edge => !edges.Contains((edge.B, edge.A)));
        return !used.Contains(false) && (part.Shape == ModelBuilderShape.Plane
            ? boundary >= 3 && topology.Length == 2 * points.Length - boundary - 2
            : boundary == 0 && topology.Length == 2 * points.Length - 4);

        bool ValidCorner(ModelBuilderCorner corner) => corner.Vertex >= 0 && corner.Vertex < points.Length
            && (part.TiledUv ? corner.Uv.U is >= -64 and <= 64 && corner.Uv.V is >= -64 and <= 64
                : corner.Uv.U is >= 0 and <= 1 && corner.Uv.V is >= 0 and <= 1);
    }

    private static Vector3D TriangleNormal(Point3D[] vertices, ModelBuilderTriangle triangle) =>
        Vector3D.CrossProduct(vertices[triangle.B.Vertex] - vertices[triangle.A.Vertex],
            vertices[triangle.C.Vertex] - vertices[triangle.A.Vertex]);

    internal static ModelBuilderVertexResult InsertBoxVertex(ModelBuilderPart part, int visibleTriangle,
        ModelBuilderPoint weights, out ModelBuilderPart updated)
    {
        updated = part;
        if (part.Shape != ModelBuilderShape.Box) return ModelBuilderVertexResult.NotABox;
        var topology = TrianglesOf(part).ToArray();
        if (part.Vertices.Length >= MaxCustomPartVertices || topology.Length + 2 > MaxCustomPartTriangles)
            return ModelBuilderVertexResult.Limit;
        var points = WorldVertices(part);
        var visible = VisibleIndices(part, topology, points);
        if (!TryWeights(weights, out var barycentric) || (uint)visibleTriangle >= visible.Length)
            return ModelBuilderVertexResult.StaleTriangle;
        return InsertVertex(part, topology, points, visible[visibleTriangle], barycentric, true, out updated);
    }

    private static bool TryWeights(ModelBuilderPoint weights, out double[] w)
    {
        w = [weights.X, weights.Y, weights.Z];
        if (w.Any(x => !double.IsFinite(x) || x < -EdgeTolerance || x > 1 + EdgeTolerance)
            || Math.Abs(w.Sum() - 1) > 3 * EdgeTolerance) return false;
        for (int i = 0; i < 3; i++)
            if (w[i] <= EdgeTolerance) w[i] = 0;
        double sum = w.Sum();
        for (int i = 0; i < 3; i++) w[i] /= sum;
        return true;
    }

    private static ModelBuilderVertexResult InsertVertex(ModelBuilderPart part, ModelBuilderTriangle[] topology,
        Point3D[] worldPoints, int sourceIndex, double[] barycentric, bool sameFaceOnly, out ModelBuilderPart updated)
    {
        updated = part;
        int zeroCount = barycentric.Count(weight => weight == 0);
        if (zeroCount >= 2) return ModelBuilderVertexResult.AtVertex;
        var source = topology[sourceIndex];
        int newVertex = part.Vertices.Length;
        var a = part.Vertices[source.A.Vertex].ToPoint();
        var position = a + (part.Vertices[source.B.Vertex].ToPoint() - a) * barycentric[1]
                         + (part.Vertices[source.C.Vertex].ToPoint() - a) * barycentric[2];
        var corner = new ModelBuilderCorner(newVertex, BlendUv(source, barycentric, part.TiledUv));
        var replacements = new Dictionary<int, ModelBuilderTriangle[]>();
        if (zeroCount == 0)
        {
            replacements[sourceIndex] = [new(source.Face, source.A, source.B, corner),
                new(source.Face, source.B, source.C, corner), new(source.Face, source.C, source.A, corner)];
        }
        else
        {
            // Share the new position but blend each triangle's own UVs, even at a hard seam.
            // Legacy box insertion permits only a diagonal within one face.
            int zero = Array.IndexOf(barycentric, 0);
            int edgeStart = (zero + 1) % 3, edgeEnd = (zero + 2) % 3;
            var start = source.Corner(edgeStart);
            var end = source.Corner(edgeEnd);
            int neighbourIndex = -1, neighbourEdge = -1;
            for (int i = 0; i < topology.Length; i++)
            {
                if (i == sourceIndex || (sameFaceOnly && topology[i].Face != source.Face)) continue;
                for (int j = 0; j < 3; j++)
                {
                    if (topology[i].Corner(j).Vertex != end.Vertex || topology[i].Corner((j + 1) % 3).Vertex != start.Vertex) continue;
                    if (neighbourIndex >= 0) return ModelBuilderVertexResult.AtBoundary;
                    neighbourIndex = i;
                    neighbourEdge = j;
                }
            }
            replacements[sourceIndex] = SplitEdge(source, edgeStart, corner);
            if (neighbourIndex >= 0)
            {
                var reverse = topology[neighbourIndex];
                var neighbourWeights = new double[3];
                neighbourWeights[neighbourEdge] = barycentric[edgeEnd];
                neighbourWeights[(neighbourEdge + 1) % 3] = barycentric[edgeStart];
                replacements[neighbourIndex] = SplitEdge(reverse, neighbourEdge,
                    new(newVertex, BlendUv(reverse, neighbourWeights, part.TiledUv)));
            }
            else if (sameFaceOnly || part.Shape != ModelBuilderShape.Plane) return ModelBuilderVertexResult.AtBoundary;
        }

        var inserted = new ModelBuilderPoint(position.X, position.Y, position.Z);
        Point3D[] extendedWorld = [.. worldPoints, Transform(part, inserted)];
        if (replacements.Values.SelectMany(triangles => triangles).Any(triangle =>
            TriangleNormal(extendedWorld, triangle).LengthSquared < RenderThreshold(part))) return ModelBuilderVertexResult.Degenerate;
        var result = new List<ModelBuilderTriangle>(topology.Length + 2);
        if (part.LocalReference is not null)
        {
            // The project records sparse edits by index. Keep untouched
            // triangles in place, even when splitting the first face.
            result.AddRange(topology);
            foreach (var (index, replacement) in replacements)
            {
                result[index] = replacement[0];
                for (int i = 1; i < replacement.Length; i++) result.Add(replacement[i]);
            }
        }
        else
            for (int i = 0; i < topology.Length; i++)
            {
                if (replacements.TryGetValue(i, out var replacement)) result.AddRange(replacement);
                else result.Add(topology[i]);
            }
        updated = part with { Vertices = [.. part.Vertices, inserted], Topology = result.ToArray() };
        return ModelBuilderVertexResult.Added;
    }

    private static ModelBuilderTriangle[] SplitEdge(ModelBuilderTriangle triangle, int start, ModelBuilderCorner vertex)
    {
        var a = triangle.Corner(start);
        var b = triangle.Corner((start + 1) % 3);
        var c = triangle.Corner((start + 2) % 3);
        return [new(triangle.Face, a, vertex, c), new(triangle.Face, vertex, b, c)];
    }

    private static ModelBuilderUv BlendUv(ModelBuilderTriangle triangle, double[] weights, bool tiled) => ClampUv(
        triangle.A.Uv.U * weights[0] + triangle.B.Uv.U * weights[1] + triangle.C.Uv.U * weights[2],
        triangle.A.Uv.V * weights[0] + triangle.B.Uv.V * weights[1] + triangle.C.Uv.V * weights[2], tiled);

    private static ModelBuilderUv ClampUv(double u, double v, bool tiled) => tiled
        ? new(Math.Clamp(u, -64, 64), Math.Clamp(v, -64, 64))
        : new(Math.Clamp(u, 0, 1), Math.Clamp(v, 0, 1));
}
