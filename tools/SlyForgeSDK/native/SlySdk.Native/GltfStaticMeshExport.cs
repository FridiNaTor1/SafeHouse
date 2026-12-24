using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal static class GltfStaticMeshExport
{
    internal static byte[] Write(IReadOnlyList<GltfModels.Part> parts, string name)
    {
        using var buffer = new MemoryStream();
        using var writer = new BinaryWriter(buffer);
        var bufferViews = new List<object>();
        var accessors = new List<object>();
        var materials = new List<object>();
        var primitives = new List<object>();

        foreach (var part in parts)
        {
            var geometry = part.Geometry;
            var points = geometry.Positions;
            var indices = geometry.TriangleIndices;
            var bounds = geometry.Bounds;
            var attributes = new Dictionary<string, int>();
            attributes["POSITION"] = AddAccessor(5126, points.Count, "VEC3", 34962, () =>
            {
                foreach (var point in points)
                {
                    writer.Write((float)point.X);
                    writer.Write((float)point.Y);
                    writer.Write((float)point.Z);
                }
            }, [bounds.X, bounds.Y, bounds.Z], [bounds.X + bounds.SizeX, bounds.Y + bounds.SizeY, bounds.Z + bounds.SizeZ]);
            if (geometry.Normals.Count == points.Count)
                attributes["NORMAL"] = AddAccessor(5126, points.Count, "VEC3", 34962, () =>
                {
                    foreach (var normal in geometry.Normals)
                    {
                        writer.Write((float)normal.X);
                        writer.Write((float)normal.Y);
                        writer.Write((float)normal.Z);
                    }
                });
            if (geometry.TextureCoordinates.Count == points.Count)
                attributes["TEXCOORD_0"] = AddAccessor(5126, points.Count, "VEC2", 34962, () =>
                {
                    foreach (var uv in geometry.TextureCoordinates)
                    {
                        writer.Write((float)uv.X);
                        writer.Write((float)uv.Y);
                    }
                });
            var faces = AddAccessor(5125, indices.Count, "SCALAR", 34963, () =>
            {
                foreach (var index in indices) writer.Write((uint)index);
            });
            var color = part.Color;
            primitives.Add(new { attributes, indices = faces, material = materials.Count });
            materials.Add(new
            {
                name = part.MaterialName ?? $"Material {materials.Count + 1}",
                pbrMetallicRoughness = new { baseColorFactor = new[] { color.ScR, color.ScG, color.ScB, color.ScA }, metallicFactor = 0 }
            });
        }

        var json = JsonSerializer.SerializeToUtf8Bytes(new
        {
            asset = new { version = "2.0", generator = "Sly SDK" },
            scene = 0, scenes = new[] { new { nodes = new[] { 0 } } },
            nodes = new[] { new { name, mesh = 0 } }, meshes = new[] { new { name, primitives } },
            accessors, bufferViews, buffers = new[] { new { byteLength = buffer.Length } }, materials
        });
        var padded = checked((json.Length + 3) & ~3);
        var total = checked(28 + padded + (int)buffer.Length);
        if (total > 128 * 1024 * 1024) throw new InvalidDataException("This mesh exceeds the 128 MB project limit.");
        var glb = new byte[total];
        "glTF"u8.CopyTo(glb);
        BinaryPrimitives.WriteInt32LittleEndian(glb.AsSpan(4, 4), 2);
        BinaryPrimitives.WriteInt32LittleEndian(glb.AsSpan(8, 4), total);
        BinaryPrimitives.WriteInt32LittleEndian(glb.AsSpan(12, 4), padded);
        "JSON"u8.CopyTo(glb.AsSpan(16));
        glb.AsSpan(20, padded).Fill(0x20);
        json.CopyTo(glb.AsSpan(20));
        BinaryPrimitives.WriteInt32LittleEndian(glb.AsSpan(20 + padded, 4), (int)buffer.Length);
        "BIN\0"u8.CopyTo(glb.AsSpan(24 + padded));
        buffer.GetBuffer().AsSpan(0, (int)buffer.Length).CopyTo(glb.AsSpan(28 + padded));
        return glb;

        int AddAccessor(int type, int count, string layout, int target, Action write, double[]? min = null, double[]? max = null)
        {
            var offset = buffer.Position;
            write();
            var accessor = new Dictionary<string, object>
            {
                ["bufferView"] = bufferViews.Count, ["componentType"] = type, ["type"] = layout, ["count"] = count
            };
            if (min is not null) accessor["min"] = min;
            if (max is not null) accessor["max"] = max;
            bufferViews.Add(new { buffer = 0, byteOffset = offset, byteLength = buffer.Position - offset, target });
            accessors.Add(accessor);
            return accessors.Count - 1;
        }
    }
}
