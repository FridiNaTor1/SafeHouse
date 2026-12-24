using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal static class GltfRig
{
    internal sealed record Joint(int Node, string Label, Point3D LocalPosition, Point3D Position,
        Point3D? ParentPosition, int? ParentNode);
    internal sealed record Rig(int Skins, Joint[] Joints, string[] Clips);

    internal static Rig? Read(Stream source)
    {
        Span<byte> header = stackalloc byte[20];
        source.ReadExactly(header);
        JsonDocument document;
        if (header[..4].SequenceEqual("glTF"u8))
        {
            var size = BinaryPrimitives.ReadInt32LittleEndian(header[12..16]);
            if (!header[16..20].SequenceEqual("JSON"u8) || size <= 0 || size > source.Length - header.Length)
                throw new InvalidDataException("Invalid GLB skeleton document.");
            var json = new byte[size];
            source.ReadExactly(json);
            document = JsonDocument.Parse(json);
        }
        else
        {
            source.Position = 0;
            document = JsonDocument.Parse(source);
        }

        using (document)
        {
            var root = document.RootElement;
            if (!root.TryGetProperty("skins", out var skins) || skins.GetArrayLength() == 0) return null;
            var nodes = root.GetProperty("nodes");
            var parents = GltfSkinning.ReadParents(nodes);
            var joints = skins.EnumerateArray().SelectMany(skin => skin.GetProperty("joints").EnumerateArray())
                .Select(joint => joint.GetInt32()).Distinct().ToHashSet();
            var matrices = new Dictionary<int, Matrix3D>();

            var result = joints.Order().Select(id =>
            {
                var name = nodes[id].TryGetProperty("name", out var label) ? label.GetString() : null;
                var parent = parents[id];
                for (int depth = 0; parent >= 0 && !joints.Contains(parent) && depth < 256; depth++)
                    parent = parents[parent];
                var local = GltfModels.NodeTransform(nodes[id]).Transform(new Point3D());
                var belongsToRig = parent >= 0 && joints.Contains(parent);
                return new Joint(id, $"[{id}] {name ?? $"Joint {id}"}", local, Position(id),
                    belongsToRig ? Position(parent) : null, belongsToRig ? parent : null);
            }).ToArray();
            var clips = root.TryGetProperty("animations", out var animations)
                ? animations.EnumerateArray().Select((clip, index) => clip.TryGetProperty("name", out var name)
                    ? name.GetString() ?? $"Clip {index + 1}" : $"Clip {index + 1}").ToArray() : [];
            return new Rig(skins.GetArrayLength(), result, clips);

            Point3D Position(int id) => WorldMatrix(id, 0).Transform(new Point3D());

            Matrix3D WorldMatrix(int id, int depth)
            {
                if (depth > 256) throw new InvalidDataException("Invalid skeleton hierarchy.");
                if (matrices.TryGetValue(id, out var saved)) return saved;
                var transform = GltfModels.NodeTransform(nodes[id]);
                if (parents[id] >= 0) transform.Append(WorldMatrix(parents[id], depth + 1));
                matrices[id] = transform;
                return transform;
            }
        }
    }
}
