using System.IO;
using System.Numerics;
using System.Text;
using System.Text.Json;
using System.Windows.Media.Media3D;
using Quaternion = System.Numerics.Quaternion;

namespace SlySdk.Native;

internal static partial class JetpackProject
{
    private static (byte[] Model, string Animation, bool HasPlumes) PrepareModel(byte[] glb, JetpackRecipe recipe)
    {
        if (glb.Length > SafeHouseGadgetModels.MaximumBytes)
            throw new InvalidDataException("Choose a GLB up to 32 MiB.");
        // Rig Workshop and Model Builder can add private buffers and PNG data
        // URIs. The native attachment loader requires one embedded BIN chunk.
        var packed = PlayerGlbBuffer.Pack(glb);
        var root = GltfMaterialEdit.ReadDocument(packed, out int jsonSize);
        if (root["extensionsRequired"]?.AsArray().Count > 0 ||
            root["nodes"]?.AsArray().Any(node => node?["extensions"]?["EXT_mesh_gpu_instancing"] is not null) == true)
            throw new InvalidDataException("Export an uncompressed GLB with instances applied and no required extensions.");
        var model = root.Remove("animations") ? GltfMaterialEdit.WriteDocument(packed, jsonSize, root) : (byte[])packed.Clone();
        if (model.Length > 1024 * 1024)
            throw new InvalidDataException("The packed jetpack model exceeds 1 MiB. Reduce texture or mesh size.");
        SafeHouseGadgetModels.ValidateGlb(model);
        var motion = recipe.Clip < 0 ? null : GltfModels.ReadAnimation(packed);
        var parts = motion?.Parts.ToArray() ?? GltfModels.Read(model).ToArray();
        if (parts.Length > 64 || parts.Sum(p => p.Triangles) > 16384 ||
            parts.Sum(p => p.Geometry.Positions.Count) > 98304 ||
            parts.Any(p => p.Triangles == 0 || p.Geometry.TriangleIndices.Count % 3 != 0))
            throw new InvalidDataException("Use at most 64 mesh primitives, 16,384 complete triangles and 98,304 vertices.");
        if (root["images"]?.AsArray().Count > 8 || parts.Any(p => p.BaseColor?.SourcePixels is { PixelWidth: > 1024 } or { PixelHeight: > 1024 }))
            throw new InvalidDataException("Use up to eight embedded PNG or JPEG textures at most 1024 × 1024 pixels each.");
        foreach (var part in parts)
        {
            if (part.MaterialIndex is not int index ||
                root["materials"]?[index]?["pbrMetallicRoughness"]?["baseColorTexture"] is not { } texture) continue;
            if (part.BaseColor is null || (texture["texCoord"]?.GetValue<int>() ?? 0) != 0 ||
                texture["extensions"]?["KHR_texture_transform"] is not null)
                throw new InvalidDataException("Bake texture transforms and use TEXCOORD_0 for the base color.");
        }
        if (motion is not null && recipe.Clip >= motion.Clips.Length) throw new InvalidDataException("This animation clip is missing.");
        var clip = motion?.Clips[recipe.Clip];
        if (clip?.Error is not null) throw new InvalidDataException(clip.Error);
        if (clip != null && !(clip.Duration >= .001 && double.IsFinite(clip.Duration)))
            throw new InvalidDataException("This clip needs a positive duration of at least one millisecond.");
        var hierarchy = JsonSerializer.SerializeToElement(root["nodes"]);
        var plumes = AddAstraPlumes(ref model, hierarchy, parts, recipe, clip);
        var source = motion == null && plumes.Length == 0 ? NoAnimation
            : BakeClip(motion, clip, hierarchy, recipe.Speed, plumes);
        return (model, source, plumes.Length > 0);
    }

    private static string BakeClip(GltfAnimation? motion, GltfAnimation.Clip? clip, JsonElement nodes,
        double speed, Plume[] plumes)
    {
        var parents = GltfSkinning.ReadParents(nodes);
        var targets = clip?.Channels.Select(c => c.Node).ToHashSet() ?? [];
        // A rotating parent may be an empty hinge. The host can pose drawable
        // nodes only. Descendants of the same animated parent share one delta.
        var tracks = new List<int>();
        var parts = new List<(int Node, int Track, Vector3D Shift)>();
        foreach (var mesh in motion?.Parts.Select(p => p.NodeOrdinal).Distinct() ?? [])
        {
            int target = mesh;
            while (target >= 0 && !targets.Contains(target)) target = parents[target];
            if (target < 0) continue;
            if (!tracks.Contains(target)) tracks.Add(target);
            parts.Add((mesh, tracks.IndexOf(target), default));
        }
        if ((clip != null && parts.Count == 0) || parts.Count + plumes.Length > 32)
            throw new InvalidDataException("Choose a clip moving between 1 and 32 drawable jetpack nodes.");
        foreach (var plume in plumes)
        {
            int index = parts.FindIndex(part => part.Node == plume.Outlet);
            if (index < 0 && !tracks.Contains(-1)) tracks.Add(-1);
            parts.Add((plume.Node, index < 0 ? tracks.IndexOf(-1) : parts[index].Track, plume.Shift));
        }
        // Leave headroom for the C++ guest, stack and standard example within
        // the SDK's 256 KiB initial memory. Each rigid sample uses 28 bytes.
        const int maxKeys = 3500;
        var duration = (clip?.Duration ?? 1) / speed;
        if (duration * 12 * tracks.Count > maxKeys)
            throw new InvalidDataException("Shorten the clip or animate fewer separate hinges to keep at least 12 samples per second.");
        int frames = clip == null ? 1 : Math.Clamp((int)Math.Ceiling(duration * 60), 2, maxKeys / tracks.Count);
        var rest = clip == null ? [] : motion!.Sample(clip with { Channels = [] }, 0, transformsOnly: true).WorldTransforms;
        var inverse = tracks.Select(node =>
        {
            if (node < 0) return Matrix3D.Identity;
            var matrix = rest[node];
            if (!matrix.HasInverse) throw new InvalidDataException($"Node {node} has no invertible rest transform.");
            matrix.Invert();
            return matrix;
        }).ToArray();

        var code = new StringBuilder();
        code.AppendLine("inline constexpr bool animated = true;");
        code.AppendLine($"inline constexpr float cyclesPerSecond = {Float(1 / duration)};");
        code.AppendLine("struct Part { unsigned node, track; PoseVector shift; };");
        code.AppendLine("struct Key { PoseVector axis; float degrees; PoseVector offset; };");
        code.AppendLine("inline constexpr Part parts[] = {");
        foreach (var (node, track, shift) in parts)
            code.AppendLine($"    {{ {node}, {track}, {{ {Float(shift.X)}, {Float(shift.Y)}, {Float(shift.Z)} }} }},");
        code.AppendLine("};");
        code.AppendLine($"inline constexpr Key samples[][{tracks.Count}] = {{");
        for (int frame = 0; frame < frames; frame++)
        {
            var pose = clip == null ? null : motion!.Sample(clip, frame * clip.Duration / frames, transformsOnly: true);
            code.AppendLine("    {");
            for (int i = 0; i < tracks.Count; i++)
            {
                // WPF uses row vectors. Applying inverse(rest) then current
                // gives the delta for vertices already baked in model space.
                var delta = tracks[i] < 0 ? Matrix3D.Identity : inverse[i] * pose!.WorldTransforms[tracks[i]];
                code.Append("        ").Append(Key(delta)).AppendLine(",");
            }
            code.AppendLine("    },");
        }
        code.AppendLine("};");
        bool flowing = plumes is [{ Strength: > 0 }, ..];
        if (flowing) code.AppendLine(ExhaustMotion(plumes[0]));
        return code.Append(Animate(flowing)).ToString();
    }

    private static string Key(Matrix3D delta)
    {
        var matrix = new Matrix4x4(
            (float)delta.M11, (float)delta.M12, (float)delta.M13, 0,
            (float)delta.M21, (float)delta.M22, (float)delta.M23, 0,
            (float)delta.M31, (float)delta.M32, (float)delta.M33, 0,
            0, 0, 0, 1);
        // A non-uniformly scaled parent can also introduce shear. Never
        // approximate a changing scale or a reflection as a pure rotation.
        var check = matrix * Matrix4x4.Transpose(matrix);
        if (!(Math.Abs(matrix.GetDeterminant() - 1) < .0001f &&
            Math.Abs(check.M11 - 1) < .0001f && Math.Abs(check.M22 - 1) < .0001f && Math.Abs(check.M33 - 1) < .0001f &&
            Math.Abs(check.M12) < .0001f && Math.Abs(check.M13) < .0001f && Math.Abs(check.M23) < .0001f))
            throw new InvalidDataException("Jetpack clips support rigid rotation and translation. Remove changing scale or shear.");
        if (!(Math.Abs(delta.OffsetX) <= 100 && Math.Abs(delta.OffsetY) <= 100 && Math.Abs(delta.OffsetZ) <= 100))
            throw new InvalidDataException("A jetpack part exceeds the 100 m movement limit.");
        var rotation = Quaternion.Normalize(Quaternion.CreateFromRotationMatrix(matrix));
        if (rotation.W < 0) rotation = -rotation;
        var normal = new Vector3(rotation.X, rotation.Y, rotation.Z);
        float length = normal.Length();
        var axis = length > 0 ? normal / length : Vector3.UnitY;
        var degrees = 360 * Math.Atan2(length, rotation.W) / Math.PI;
        return $"{{ {{ {Float(axis.X)}, {Float(axis.Y)}, {Float(axis.Z)} }}, {Float(degrees)}, " +
            $"{{ {Float(delta.OffsetX)}, {Float(delta.OffsetY)}, {Float(delta.OffsetZ)} }} }}";
    }
}
