using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal static class GltfStaticMeshExport
{
    internal sealed record Placement(string Name, Point3D Translation, Quaternion Rotation, Vector3D Scale);
    internal sealed record Attachment(string Name, string Kind, Point3D Position, Quaternion Rotation);
    internal sealed record RigidMotion(string Name, int[] Parts, int Hinge, float Seconds, Quaternion Open);

    internal static byte[] Write(IReadOnlyList<GltfModels.Part> parts, string name, IReadOnlyList<Placement>? placements = null,
        IReadOnlyList<Attachment>? attachments = null, IReadOnlyList<RigidMotion>? motions = null)
    {
        if (placements is not null && parts.Count != placements.Count)
            throw new ArgumentException("Each exported mesh part needs its own node placement.", nameof(placements));
        var animated = motions is { Count: > 0 };
        if (animated && (placements is null || attachments is null))
            throw new ArgumentException("Rigid animation needs separate mesh and hinge nodes.", nameof(motions));
        var byPart = animated ? motions!.SelectMany(motion => motion.Parts.Select(part => (part, motion)))
            .ToDictionary(link => link.part, link => link.motion) : null;
        var byHinge = animated ? motions!.ToDictionary(motion => motion.Hinge) : null;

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

        Array nodes = placements is null ? new[] { new { name, mesh = 0 } } : placements.Select((part, mesh) =>
        {
            if (byPart is not null && byPart.TryGetValue(mesh, out var motion)) part = RelativeTo(part, attachments![motion.Hinge]);
            return new
            {
                name = part.Name, mesh,
                translation = new[] { part.Translation.X, part.Translation.Y, part.Translation.Z },
                rotation = QuaternionValues(part.Rotation),
                scale = new[] { part.Scale.X, part.Scale.Y, part.Scale.Z }
            };
        }).ToArray();
        if (attachments is { Count: > 0 })
            nodes = nodes.Cast<object>().Concat(attachments.Select((point, index) => AttachmentNode(point,
                byHinge is not null && byHinge.TryGetValue(index, out var motion) ? motion.Parts : null))).ToArray();
        object meshes = placements is null ? new[] { new { name, primitives } }
            : placements.Select((part, index) => new { name = part.Name, primitives = new[] { primitives[index] } }).ToArray();
        var sceneNodes = Enumerable.Range(0, nodes.Length).Where(index => byPart is null || !byPart.ContainsKey(index)).ToArray();
        var animations = animated ? motions!.SelectMany(BuildClips).ToArray() : null;
        var gltf = new Dictionary<string, object>
        {
            ["asset"] = new { version = "2.0", generator = "Sly SDK" },
            ["scene"] = 0, ["scenes"] = new[] { new { nodes = sceneNodes } }, ["nodes"] = nodes, ["meshes"] = meshes,
            ["accessors"] = accessors, ["bufferViews"] = bufferViews, ["buffers"] = new[] { new { byteLength = buffer.Length } },
            ["materials"] = materials
        };
        if (animations is not null) gltf["animations"] = animations;
        var json = JsonSerializer.SerializeToUtf8Bytes(gltf);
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

        IEnumerable<object> BuildClips(RigidMotion motion)
        {
            var input = AddAccessor(5126, 2, "SCALAR", null, () => { writer.Write(0f); writer.Write(motion.Seconds); }, [0], [motion.Seconds]);
            var closed = attachments![motion.Hinge].Rotation;
            var node = placements!.Count + motion.Hinge;
            yield return Clip(motion.Name + "_open", closed, motion.Open);
            yield return Clip(motion.Name + "_close", motion.Open, closed);

            object Clip(string clipName, Quaternion from, Quaternion to)
            {
                var output = AddAccessor(5126, 2, "VEC4", null, () =>
                {
                    foreach (var value in QuaternionValues(from).Concat(QuaternionValues(to))) writer.Write((float)value);
                });
                return new
                {
                    name = clipName,
                    samplers = new[] { new { input, output, interpolation = "LINEAR" } },
                    channels = new[] { new { sampler = 0, target = new { node, path = "rotation" } } }
                };
            }
        }

        int AddAccessor(int type, int count, string layout, int? target, Action write, double[]? min = null, double[]? max = null)
        {
            var offset = buffer.Position;
            write();
            var accessor = new Dictionary<string, object>
            {
                ["bufferView"] = bufferViews.Count, ["componentType"] = type, ["type"] = layout, ["count"] = count
            };
            if (min is not null) accessor["min"] = min;
            if (max is not null) accessor["max"] = max;
            var length = buffer.Position - offset;
            bufferViews.Add(target is int typeId
                ? (object)new { buffer = 0, byteOffset = offset, byteLength = length, target = typeId }
                : new { buffer = 0, byteOffset = offset, byteLength = length });
            accessors.Add(accessor);
            return accessors.Count - 1;
        }
    }

    private static double[] QuaternionValues(Quaternion rotation) => [rotation.X, rotation.Y, rotation.Z, rotation.W];

    private static object AttachmentNode(Attachment point, int[]? children)
    {
        var translation = new[] { point.Position.X, point.Position.Y, point.Position.Z };
        var rotation = QuaternionValues(point.Rotation);
        var extras = new { slyForgeAttachmentType = point.Kind };
        return children is null
            ? new { name = point.Name, translation, rotation, extras }
            : new { name = point.Name, translation, rotation, extras, children };
    }

    private static Placement RelativeTo(Placement part, Attachment parent)
    {
        var inverse = parent.Rotation;
        inverse.Invert();
        var basis = Matrix3D.Identity;
        basis.Rotate(inverse);
        var local = basis.Transform(part.Translation - parent.Position);
        var rotation = inverse * part.Rotation;
        rotation.Normalize();
        return part with { Translation = new Point3D(local.X, local.Y, local.Z), Rotation = rotation };
    }
}
