using System.IO;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using static System.Buffers.Binary.BinaryPrimitives;

namespace SlySdk.Native;

// Attach a rig to an in-memory local preview. The source GLB and the original
// binary chunk are never edited. No weight data is inferred from proximity.
internal static class LevelSkin
{
    public static byte[] Attach(byte[] model, byte[]? sfb, int oid, int cid, int[] parents,
        Matrix4x4[] rest, out int firstNode, out bool bound)
    {
        var root = GltfMaterialEdit.ReadDocument(model, out var length);
        var nodes = root["nodes"]!.AsArray();
        var roots = root["scenes"]![root["scene"]?.GetValue<int>() ?? 0]!["nodes"]!.AsArray();
        firstNode = nodes.Count;
        if (root["skins"] is JsonArray { Count: > 0 } || nodes.Any(n => n?["skin"] != null))
            throw new InvalidDataException("This preview already has a skin.");
        if (parents.Length == 0 || parents.Length != rest.Length || parents.Length > 25_000 - firstNode)
            throw new InvalidDataException("The level rig has an invalid joint count.");

        var local = new Matrix4x4[rest.Length];
        var joints = new JsonArray();
        for (int i = 0; i < parents.Length; ++i)
        {
            if (parents[i] < -1 || parents[i] >= parents.Length || !Finite(rest[i]))
                throw new InvalidDataException("The level rig contains an invalid parent or rest transform.");
            joints.Add(firstNode + i);
            if (!Matrix4x4.Decompose(rest[i], out var scale, out var rotation, out var position))
            {
                // Static sheared offsets cannot be represented as TRS. Keep the
                // original basis for their children and inverse binds.
                var m = local[i] = rest[i];
                nodes.Add(new JsonObject
                {
                    ["name"] = $"Joint {i}",
                    ["matrix"] = new JsonArray(m.M11,m.M12,m.M13,m.M14, m.M21,m.M22,m.M23,m.M24,
                        m.M31,m.M32,m.M33,m.M34, m.M41,m.M42,m.M43,m.M44)
                });
                continue;
            }
            // Animation tracks address TRS properties. Build the bind pose from the
            // same components the glTF reader will actually evaluate.
            rotation = Quaternion.Normalize(rotation);
            local[i] = Matrix4x4.CreateScale(scale) * Matrix4x4.CreateFromQuaternion(rotation)
                * Matrix4x4.CreateTranslation(position);
            nodes.Add(new JsonObject
            {
                ["name"] = $"Joint {i}",
                ["translation"] = new JsonArray(position.X, position.Y, position.Z),
                ["rotation"] = new JsonArray(rotation.X, rotation.Y, rotation.Z, rotation.W),
                ["scale"] = new JsonArray(scale.X, scale.Y, scale.Z)
            });
        }

        int? skeleton = null;
        int rootCount = 0;
        var inverseBind = new byte[64 * local.Length];
        for (int i = 0; i < parents.Length; ++i)
        {
            if (parents[i] < 0)
            {
                skeleton = firstNode + i;
                roots.Add(firstNode + i);
                rootCount++;
            }
            else
            {
                var parent = nodes[firstNode + parents[i]]!;
                (parent["children"] ??= new JsonArray()).AsArray().Add(firstNode + i);
            }
            // Numerics and WPF both use row vectors. The flattened rows are the
            // column-major glTF representation of the equivalent transform.
            var world = local[i];
            int depth = 0;
            for (int p = parents[i]; p >= 0; p = parents[p])
            {
                if (++depth > 256 || depth >= local.Length)
                    throw new InvalidDataException("The level rig has a cyclic or excessively deep hierarchy.");
                world *= local[p];
            }
            if (!Matrix4x4.Invert(world, out var inverse) || !Finite(inverse))
                throw new InvalidDataException("The level rig has a non-invertible rest transform.");
            MemoryMarshal.Write(inverseBind.AsSpan(64 * i), in inverse);
        }

        // Keep the skin as an unreferenced joint list for the rig inspector if
        // there is no proven correspondence to every vertex of this preview.
        bool mixed = false;
        bound = sfb != null && Bind(root, model.AsSpan(20 + length), sfb, oid, cid, parents.Length, out mixed);
        if (bound && mixed)
        {
            // A joint omitted from the actor palette may carry part of the weight.
            // Preserve that fraction at rest without shifting any source ordinal.
            roots.Add(nodes.Count);
            joints.Add(nodes.Count);
            nodes.Add(new JsonObject { ["name"] = "Static remainder",
                ["extras"] = new JsonObject { ["slyForgeCompensation"] = true } });
            rootCount++;
            Array.Resize(ref inverseBind, 64 * joints.Count);
            var identity = Matrix4x4.Identity;
            MemoryMarshal.Write(inverseBind.AsSpan(64 * local.Length), in identity);
        }
        var skin = new JsonObject
        {
            ["joints"] = joints,
            ["inverseBindMatrices"] = RigWorkshopDocument.AddAccessor(root, inverseBind, joints.Count, "MAT4", 5126)
        };
        if (rootCount == 1) skin["skeleton"] = skeleton;
        root["skins"] = new JsonArray(skin);
        return GltfMaterialEdit.WriteDocument(model, length, root);
    }

    private static bool Finite(Matrix4x4 value)
    {
        foreach (float component in MemoryMarshal.Cast<Matrix4x4, float>(MemoryMarshal.CreateReadOnlySpan(ref value, 1)))
            if (!float.IsFinite(component)) return false;
        return true;
    }

    private static bool Bind(JsonObject root, ReadOnlySpan<byte> chunk, ReadOnlySpan<byte> sfb,
        int oid, int cid, int jointCount, out bool mixed)
    {
        mixed = false;
        const int rowSize = 24;
        if (sfb.Length < 20 || !sfb.StartsWith("SFB1"u8) || ReadInt32LittleEndian(sfb[4..]) != oid ||
            ReadInt32LittleEndian(sfb[8..]) != cid || ReadInt32LittleEndian(sfb[12..]) != jointCount ||
            chunk.Length < 8 || !chunk.Slice(4,4).SequenceEqual("BIN\0"u8) ||
            ReadInt32LittleEndian(chunk) != chunk.Length - 8 || root["buffers"]![0]!["uri"] != null ||
            root["meshes"] is not JsonArray { Count: 1 } meshes ||
            meshes[0]!["primitives"] is not JsonArray { Count: > 0 and <= 4096 } primitives ||
            ReadInt32LittleEndian(sfb[16..]) != primitives.Count) return false;

        // SFB1 uses the raw, already-placed vertices of a single identity mesh.
        var nodes = root["nodes"]!.AsArray();
        var objects = nodes.OfType<JsonObject>().Where(n => n["mesh"] != null).ToArray();
        var roots = root["scenes"]![root["scene"]?.GetValue<int>() ?? 0]!["nodes"]!.AsArray();
        if (objects.Length != 1 || objects[0]["mesh"]!.GetValue<int>() != 0 ||
            !GltfModels.NodeTransform(objects[0].Deserialize<JsonElement>()).IsIdentity) return false;
        var meshIndex = nodes.IndexOf(objects[0]);
        if (!roots.Any(index => index?.GetValue<int>() == meshIndex)) return false;
        var binary = chunk[8..];
        var staged = new List<(JsonObject Attributes, int Count, byte[] Joints, byte[] Weights)>();
        bool anyWeight = false;
        int cursor = 20, vertices = 0;
        foreach (var primitive in primitives)
        {
            if (primitive?["attributes"] is not JsonObject attributes || attributes["POSITION"] == null ||
                attributes["WEIGHTS_0"] != null || attributes["JOINTS_0"] != null || cursor > sfb.Length - 4)
                return false;
            var position = root["accessors"]![attributes["POSITION"]!.GetValue<int>()]!;
            var count = ReadInt32LittleEndian(sfb[cursor..]);
            cursor += 4;
            if (count < 1 || count > GltfAnimation.MaxPreviewVertices - vertices || count > (sfb.Length - cursor) / rowSize ||
                position["count"]!.GetValue<int>() != count || position["componentType"]!.GetValue<int>() != 5126 ||
                position["type"]!.GetValue<string>() != "VEC3" || position["sparse"] != null) return false;
            vertices += count;
            var view = root["bufferViews"]![position["bufferView"]!.GetValue<int>()]!;
            int start = view["byteOffset"]?.GetValue<int>() ?? 0;
            int width = view["byteLength"]!.GetValue<int>();
            int offset = position["byteOffset"]?.GetValue<int>() ?? 0;
            int stride = view["byteStride"]?.GetValue<int>() ?? 12;
            if (view["buffer"]!.GetValue<int>() != 0 || start < 0 || width < 0 || start > binary.Length - width ||
                stride < 12 || offset < 0 || (long)offset + (count - 1L) * stride + 12 > width) return false;

            var ids = new byte[count * 8];
            var weights = new byte[count * 4];
            for (int v = 0; v < count; ++v, cursor += rowSize)
            {
                var row = sfb.Slice(cursor, rowSize);
                if (!row[..12].SequenceEqual(binary.Slice(start + offset + v * stride, 12))) return false;
                int total = 0, spare = -1;
                for (int slot = 0; slot < 4; ++slot)
                {
                    var joint = ReadUInt16LittleEndian(row[(12 + 2 * slot)..]);
                    if (joint == ushort.MaxValue || row[20 + slot] == 0) { spare = slot; continue; }
                    if (joint >= jointCount) return false;
                    WriteUInt16LittleEndian(ids.AsSpan(8 * v + 2 * slot), joint);
                    weights[4 * v + slot] = row[20 + slot];
                    total += row[20 + slot];
                }
                // An entirely unbound vertex keeps its static position in GltfSkinning.
                if (total == 0) continue;
                anyWeight = true;
                if (total == 255) continue;
                if (total > 255 || spare == -1) return false;
                mixed = true;
                WriteUInt16LittleEndian(ids.AsSpan(8 * v + 2 * spare), (ushort)jointCount);
                weights[4 * v + spare] = (byte)(255 - total);
            }
            staged.Add((attributes, count, ids, weights));
        }
        if (!anyWeight || cursor != sfb.Length) return false;
        foreach (var (attributes, count, ids, weights) in staged)
        {
            attributes["JOINTS_0"] = RigWorkshopDocument.AddAccessor(root, ids, count, "VEC4", 5123);
            var index = RigWorkshopDocument.AddAccessor(root, weights, count, "VEC4", 5121);
            root["accessors"]![index]!["normalized"] = true;
            attributes["WEIGHTS_0"] = index;
        }
        objects[0]["skin"] = 0;
        return true;
    }
}
