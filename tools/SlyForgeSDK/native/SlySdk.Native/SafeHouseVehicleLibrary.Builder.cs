using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal static partial class SafeHouseVehicleLibrary
{
    // Only opened from an already resolved, private local reference. Mesh and
    // material order are the native editor's stable identifiers within that record.
    internal static ModelBuilderDocument Builder(LocalModel model, string name)
    {
        var file = new FileInfo(model.Path);
        if (!file.Exists || (file.Attributes & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("A local vehicle model must be a regular file.");
        RequireDirectory(file.DirectoryName!);
        using var stream = file.OpenRead();
        if (stream.Length is < 28 or > SafeHouseWorldMeshes.MaxGlbBytes)
            throw new InvalidDataException("Invalid local vehicle model length.");
        var bytes = new byte[(int)stream.Length];
        stream.ReadExactly(bytes);
        if (BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(4)) != 2
            || BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(8)) != bytes.Length)
            throw new InvalidDataException("Incomplete local vehicle model.");
        SafeHouseWorldMeshes.ValidateModel(bytes);
        int jsonSize = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(12));
        using var document = JsonDocument.Parse(bytes.AsMemory(20, jsonSize));
        var root = document.RootElement;
        var nodes = root.GetProperty("nodes");
        var meshes = root.GetProperty("meshes");
        var active = root.GetProperty("scenes")[root.GetProperty("scene").GetInt32()].GetProperty("nodes");
        int count = model.Parts.Length;
        if (count is 0 or > ModelBuilderDocument.MaxPreviewParts || nodes.GetArrayLength() != count
            || meshes.GetArrayLength() != count || active.GetArrayLength() != count)
            throw new InvalidDataException("The selected vehicle no longer has the expected mesh count.");

        var primitives = GltfModels.Read(bytes);
        var bounds = Rect3D.Empty;
        foreach (var primitive in primitives) bounds.Union(primitive.Geometry.Bounds);
        double span = Math.Max(bounds.SizeX, Math.Max(bounds.SizeY, bounds.SizeZ));
        if (bounds.IsEmpty || !(span > 0) || !double.IsFinite(span))
            throw new InvalidDataException("The selected vehicle has no finite geometry.");
        // Native vehicle exports use +X forward and +Y up. Turn the nose towards
        // +Z, preserve handedness, center on the ground and never enlarge a model.
        double scale = Math.Min(1, 7 / span);
        double centerX = bounds.X + bounds.SizeX / 2, centerZ = bounds.Z + bounds.SizeZ / 2;
        ModelBuilderPoint Normalize(Point3D p) =>
            new((centerZ - p.Z) * scale, (p.Y - bounds.Y) * scale, (p.X - centerX) * scale);

        var parts = new List<ModelBuilderPart>();
        var images = new Dictionary<int, byte[]>();
        int offset = 0;
        for (int mesh = 0; mesh < count; mesh++)
        {
            var node = nodes[mesh];
            var source = model.Parts[mesh];
            if (source.Node != mesh || source.Mesh != mesh || active[mesh].GetInt32() != mesh
                || node.GetProperty("mesh").GetInt32() != mesh || node.GetProperty("name").GetString() != source.Name
                || node.TryGetProperty("children", out _))
                throw new InvalidDataException("The selected vehicle no longer matches its local mesh references.");
            int length = meshes[mesh].GetProperty("primitives").GetArrayLength();
            if (length == 0 || length > primitives.Count - offset)
                throw new InvalidDataException("A vehicle mesh is missing its original triangles.");
            var batches = Enumerable.Range(offset, length).Select(i => primitives[i]).GroupBy(primitive => primitive.MaterialIndex);
            int slot = 0;
            foreach (var batch in batches)
            {
                string key = FormattableString.Invariant($"part_{mesh}");
                if (slot != 0) key += FormattableString.Invariant($"_m{slot}");
                parts.Add(EditablePart(key, batch, Normalize, Texture(batch.Key)));
                slot++;
            }
            offset += length;
        }
        if (offset != primitives.Count || parts.Count > ModelBuilderDocument.MaxPreviewParts)
            throw new InvalidDataException("The vehicle's material groups do not fit in a Test World preview.");
        var result = new ModelBuilderDocument(name, parts.ToArray(), PreservePartPivots: true);
        result.Validate();
        return result;

        byte[]? Texture(int? material)
        {
            if (material is not int id || !root.GetProperty("materials")[id].TryGetProperty("pbrMetallicRoughness", out var pbr)
                || !pbr.TryGetProperty("baseColorTexture", out var binding)) return null;
            int texture = binding.GetProperty("index").GetInt32();
            int index = root.GetProperty("textures")[texture].GetProperty("source").GetInt32();
            if (images.TryGetValue(index, out var cached)) return cached;
            var image = root.GetProperty("images")[index];
            if (!image.TryGetProperty("bufferView", out var viewId) || image.GetProperty("mimeType").GetString() != "image/png")
                throw new InvalidDataException("A native vehicle texture must be an embedded PNG.");
            var view = root.GetProperty("bufferViews")[viewId.GetInt32()];
            int start = view.TryGetProperty("byteOffset", out var position) ? position.GetInt32() : 0;
            int size = view.GetProperty("byteLength").GetInt32();
            int binary = 28 + jsonSize;
            if (view.GetProperty("buffer").GetInt32() != 0 || start < 0 || size is < 1 or > ModelBuilderDocument.MaxPartPngBytes
                || (long)binary + start + size > bytes.Length || !bytes.AsSpan(binary - 4, 4).SequenceEqual("BIN\0"u8))
                throw new InvalidDataException("Invalid embedded vehicle texture.");
            return images[index] = bytes.AsSpan(binary + start, size).ToArray();
        }
    }

    private static ModelBuilderPart EditablePart(string key, IEnumerable<GltfModels.Part> batch,
        Func<Point3D, ModelBuilderPoint> normalize, byte[]? png)
    {
        var vertices = new List<ModelBuilderPoint>();
        var triangles = new List<ModelBuilderTriangle>();
        var indices = new Dictionary<ModelBuilderPoint, int>();
        foreach (var primitive in batch)
        {
            var geometry = primitive.Geometry;
            var corners = geometry.TriangleIndices;
            var uv = geometry.TextureCoordinates;
            if (corners.Count == 0 || uv.Count != geometry.Positions.Count)
                throw new InvalidDataException($"Missing triangles or UV coordinates for '{key}'.");
            for (int i = 0; i < corners.Count; i += 3)
                triangles.Add(new(triangles.Count, Corner(corners[i]), Corner(corners[i + 1]), Corner(corners[i + 2])));

            // Weld coincident points within this part. UVs stay on the corners,
            // so editing a position never tears a texture seam apart.
            ModelBuilderCorner Corner(int index)
            {
                var point = normalize(geometry.Positions[index]);
                if (!indices.TryGetValue(point, out int vertex))
                {
                    vertex = vertices.Count;
                    indices.Add(point, vertex);
                    vertices.Add(point);
                }
                return new(vertex, new(uv[index].X, uv[index].Y));
            }
        }
        var color = batch.First().Color;
        var part = new ModelBuilderPart(key, ModelBuilderShape.Plane, vertices.ToArray(), default, default, new(1, 1, 1),
            $"#{color.R:X2}{color.G:X2}{color.B:X2}", new(1, 1), default, png, triangles.ToArray()) { LocalReference = key };
        var center = ModelBuilderDocument.PivotOf(part);
        for (int i = 0; i < part.Vertices.Length; i++)
        {
            var p = part.Vertices[i];
            part.Vertices[i] = new(p.X - center.X, p.Y - center.Y, p.Z - center.Z);
        }
        return part with { Translation = center };
    }
}
