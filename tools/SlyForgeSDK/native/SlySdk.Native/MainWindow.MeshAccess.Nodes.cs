using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Foreign GLBs keep their topology, materials, accessors and complete BIN chunk.
    // Only write explicitly changed TRS properties on independent rigid mesh roots.
    private sealed record MeshNode(int Index, string Name, MeshPose Original, Quaternion Rotation)
    {
        internal Quaternion Orientation(MeshPose pose)
        {
            var result = Rotation * ModelBuilderDocument.Orientation(pose.Degrees);
            result.Normalize();
            return result;
        }

        internal Matrix3D Matrix(MeshPose pose)
        {
            var matrix = Matrix3D.Identity;
            matrix.Scale((Vector3D)pose.Scale.ToPoint());
            matrix.Rotate(Orientation(pose));
            matrix.Translate((Vector3D)pose.Position.ToPoint());
            return matrix;
        }
    }

    private readonly record struct MeshPose(ModelBuilderPoint Position, ModelBuilderPoint Degrees, ModelBuilderPoint Scale);

    private static MeshNode[] ReadMeshNodes(byte[] glb)
    {
        try
        {
            if (glb.Length < 20 || BinaryPrimitives.ReadInt32LittleEndian(glb.AsSpan(4)) != 2 ||
                BinaryPrimitives.ReadInt32LittleEndian(glb.AsSpan(8)) != glb.Length) return [];
            var root = GltfMaterialEdit.ReadDocument(glb, out _);
            if (root["skins"] != null || root["extensionsRequired"] != null ||
                root["extras"] is JsonObject extras && extras["slyforgeVehicle"] != null ||
                root["nodes"] is not JsonArray { Count: > 0 and <= 25_000 } nodes ||
                root["meshes"] is not JsonArray meshes ||
                root["scenes"]?[root["scene"]?.GetValue<int>() ?? 0]?["nodes"] is not JsonArray roots) return [];
            var animated = new HashSet<int>();
            foreach (var clip in root["animations"]?.AsArray() ?? [])
            foreach (var channel in clip?["channels"]?.AsArray() ?? [])
                if (channel?["target"]?["node"] is { } target) animated.Add(target.GetValue<int>());

            var result = new List<MeshNode>();
            foreach (var entry in roots)
            {
                var id = entry!.GetValue<int>();
                if (animated.Contains(id) || nodes[id] is not JsonObject node || node["mesh"] == null ||
                    node["matrix"] != null || node["skin"] != null || node["children"] != null ||
                    node["extensions"] != null || node["weights"] != null) continue;
                var mesh = meshes[node["mesh"]!.GetValue<int>()]!;
                if (mesh["primitives"] is not JsonArray { Count: > 0 } primitives ||
                    primitives.Any(p => p?["targets"] != null || p?["attributes"]?["JOINTS_0"] != null ||
                        p?["attributes"]?["WEIGHTS_0"] != null || (p?["mode"]?.GetValue<int>() ?? 4) is < 4 or > 6)) continue;
                var position = Vector(node["translation"], default);
                var scale = Vector(node["scale"], new(1,1,1));
                var rotation = Quaternion.Identity;
                if (node["rotation"] is JsonArray q)
                    rotation = new Quaternion(q[0]!.GetValue<double>(), q[1]!.GetValue<double>(),
                        q[2]!.GetValue<double>(), q[3]!.GetValue<double>());
                if (!rotation.IsNormalized || !ValidMeshVector(position, false) || !ValidMeshVector(scale, true)) continue;
                var name = node["name"]?.GetValue<string>() ?? mesh["name"]?.GetValue<string>() ?? "Mesh";
                result.Add(new(id, $"{id} · {name}", new(position, default, scale), rotation));
            }
            return result.ToArray();
        }
        catch (Exception issue) when (issue is JsonException or InvalidDataException or InvalidOperationException
            or ArgumentException or IndexOutOfRangeException or FormatException or OverflowException or NullReferenceException)
        {
            return [];
        }

        static ModelBuilderPoint Vector(JsonNode? value, ModelBuilderPoint fallback) => value == null ? fallback :
            new(value[0]!.GetValue<double>(), value[1]!.GetValue<double>(), value[2]!.GetValue<double>());
    }

    private static bool ValidMeshVector(ModelBuilderPoint point, bool scale)
    {
        bool Valid(double n) => scale ? n is >= .001 and <= 1000 : n is >= -10000 and <= 10000;
        return Valid(point.X) && Valid(point.Y) && Valid(point.Z);
    }

    private static byte[] WriteMeshNodes(byte[] original, MeshNode[] nodes, MeshPose[] poses)
    {
        var root = GltfMaterialEdit.ReadDocument(original, out var length);
        for (int i = 0; i < nodes.Length; ++i)
        {
            var part = nodes[i];
            var pose = poses[i];
            var node = root["nodes"]![part.Index]!;
            if (pose.Position != part.Original.Position)
                node["translation"] = new JsonArray(pose.Position.X, pose.Position.Y, pose.Position.Z);
            if (pose.Scale != part.Original.Scale)
                node["scale"] = new JsonArray(pose.Scale.X, pose.Scale.Y, pose.Scale.Z);
            if (pose.Degrees != default)
            {
                var q = part.Orientation(pose);
                node["rotation"] = new JsonArray(q.X, q.Y, q.Z, q.W);
            }
        }
        return GltfMaterialEdit.WriteDocument(original, length, root);
    }
}
