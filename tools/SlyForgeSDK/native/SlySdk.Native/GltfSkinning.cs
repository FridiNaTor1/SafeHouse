using System.Buffers.Binary;
using System.Collections;
using System.IO;
using System.Text.Json;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal sealed class GltfSkinning
{
    internal readonly record struct AccessorView(byte[] Buffer, int Offset, int Stride, int Count)
    {
        internal ReadOnlySpan<byte> Row(int index, int size) => Buffer.AsSpan(Offset + Stride * index, size);
    }

    internal readonly record struct Weights(AccessorView Joints, AccessorView Values, int JointWidth, int WeightWidth)
    {
        internal void Accumulate(Point3D local, Matrix3D[] palette, int vertex, ref Vector3D position, ref double total)
        {
            var joints = Joints.Row(vertex, 4 * JointWidth);
            var values = Values.Row(vertex, 4 * WeightWidth);
            for (int channel = 0; channel < 4; channel++)
            {
                var weight = ReadWeight(values, channel);
                if (weight == 0) continue;
                var joint = ReadJoint(joints, channel, palette.Length);
                var posed = palette[joint].Transform(local);
                position.X += posed.X * weight;
                position.Y += posed.Y * weight;
                position.Z += posed.Z * weight;
                total += weight;
            }
        }

        internal void AddInfluences(int vertex, int[] palette, HashSet<int> result)
        {
            var joints = Joints.Row(vertex, 4 * JointWidth);
            var values = Values.Row(vertex, 4 * WeightWidth);
            for (int channel = 0; channel < 4; channel++)
                if (ReadWeight(values, channel) > 0) result.Add(palette[ReadJoint(joints, channel, palette.Length)]);
        }

        private double ReadWeight(ReadOnlySpan<byte> values, int channel)
        {
            var weight = WeightWidth switch
            {
                1 => values[channel] / 255.0,
                2 => BinaryPrimitives.ReadUInt16LittleEndian(values[(channel * 2)..]) / 65535.0,
                _ => BinaryPrimitives.ReadSingleLittleEndian(values[(channel * 4)..])
            };
            if (!double.IsFinite(weight) || weight < 0)
                throw new InvalidDataException("A skin weight is not a finite nonnegative number.");
            return weight;
        }

        private int ReadJoint(ReadOnlySpan<byte> joints, int channel, int paletteSize)
        {
            var joint = JointWidth == 1 ? joints[channel] : BinaryPrimitives.ReadUInt16LittleEndian(joints[(channel * 2)..]);
            if (joint >= paletteSize) throw new InvalidDataException("A skin weight uses a joint outside its palette.");
            return joint;
        }
    }

    internal sealed record SkinBinding(int[] Joints, Matrix3D[] InverseBind)
    {
        internal Matrix3D[] Palette(Func<int, Matrix3D> world)
        {
            var matrices = new Matrix3D[Joints.Length];
            for (int joint = 0; joint < matrices.Length; joint++)
            {
                // WPF uses row vectors. Applying inverse bind then the joint world transform yields world-space positions.
                var matrix = InverseBind[joint];
                matrix.Append(world(Joints[joint]));
                matrices[joint] = matrix;
            }
            return matrices;
        }
    }

    internal static Point3D TransformVertex(Point3D vertex, Matrix3D world, Matrix3D[]? palette,
        Weights? first, Weights? second, int index)
    {
        if (palette is null || first is not { } influences) return world.Transform(vertex);
        var blended = new Vector3D();
        double total = 0;
        influences.Accumulate(vertex, palette, index, ref blended, ref total);
        second?.Accumulate(vertex, palette, index, ref blended, ref total);
        var posed = total > 0 ? (Point3D)(blended / total) : world.Transform(vertex);
        if (!double.IsFinite(posed.X) || !double.IsFinite(posed.Y) || !double.IsFinite(posed.Z))
            throw new InvalidDataException("A posed mesh vertex is not finite.");
        return posed;
    }

    private readonly JsonElement nodes;
    private readonly JsonElement skins;
    private readonly JsonElement accessors;
    private readonly Func<int, int, int, AccessorView> getAccessor;
    private readonly int[] parents;
    private readonly Matrix3D?[] jointWorld;
    private readonly Dictionary<int, SkinBinding> bindings = [];
    private readonly Dictionary<SkinBinding, Matrix3D[]> palettes = [];

    internal GltfSkinning(JsonElement root, Func<int, int, int, AccessorView> getAccessor)
    {
        nodes = root.GetProperty("nodes");
        skins = root.GetProperty("skins");
        accessors = root.GetProperty("accessors");
        this.getAccessor = getAccessor;
        parents = ReadParents(nodes);
        jointWorld = new Matrix3D?[parents.Length];
    }

    internal static int[] ReadParents(JsonElement nodes)
    {
        var parents = new int[nodes.GetArrayLength()];
        Array.Fill(parents, -1);
        for (int parent = 0; parent < parents.Length; parent++)
        {
            if (!nodes[parent].TryGetProperty("children", out var children)) continue;
            foreach (var child in children.EnumerateArray())
            {
                var index = child.GetInt32();
                if (index < 0 || index >= parents.Length || parents[index] != -1)
                    throw new InvalidDataException("The joint hierarchy has an invalid or repeated child.");
                parents[index] = parent;
            }
        }
        return parents;
    }

    internal Matrix3D[]? Palette(JsonElement node)
    {
        if (Binding(node) is not { } binding) return null;
        if (!palettes.TryGetValue(binding, out var saved))
            palettes[binding] = saved = binding.Palette(joint => World(joint, 0));
        return saved;
    }

    internal SkinBinding? Binding(JsonElement node)
    {
        if (!node.TryGetProperty("skin", out var skin)) return null;
        var index = skin.GetInt32();
        if (bindings.TryGetValue(index, out var saved)) return saved;
        var definition = skins[index];
        var joints = definition.GetProperty("joints").EnumerateArray().Select(joint => joint.GetInt32()).ToArray();
        var matrices = new Matrix3D[joints.Length];
        AccessorView? inverseBind = null;
        if (definition.TryGetProperty("inverseBindMatrices", out var accessor))
        {
            var ordinal = accessor.GetInt32();
            if (accessors[ordinal].GetProperty("type").GetString() != "MAT4")
                throw new InvalidDataException("A skin inverse bind accessor must contain 4×4 matrices.");
            inverseBind = getAccessor(ordinal, 64, 5126);
            if (inverseBind.Value.Count < matrices.Length)
                throw new InvalidDataException("The inverse bind matrix count is smaller than the joint palette.");
        }

        for (int joint = 0; joint < matrices.Length; joint++)
        {
            if (joints[joint] < 0 || joints[joint] >= parents.Length)
                throw new InvalidDataException("A palette joint has an invalid hierarchy index.");
            matrices[joint] = inverseBind is { } source ? ReadMatrix(source.Row(joint, 64)) : Matrix3D.Identity;
        }
        saved = new SkinBinding(joints, matrices);
        bindings.Add(index, saved);
        return saved;
    }

    internal Weights? ReadWeights(JsonElement attributes, int set, int vertices)
    {
        bool hasJoints = attributes.TryGetProperty($"JOINTS_{set}", out var joint);
        bool hasWeights = attributes.TryGetProperty($"WEIGHTS_{set}", out var weight);
        if (!hasJoints && !hasWeights) return null;
        if (!hasJoints || !hasWeights) throw new InvalidDataException("A skinned primitive must have matching joint and weight attributes.");
        var jointIndex = joint.GetInt32();
        var weightIndex = weight.GetInt32();
        var jointAccessor = accessors[jointIndex];
        var weightAccessor = accessors[weightIndex];
        var jointType = jointAccessor.GetProperty("componentType").GetInt32();
        var weightType = weightAccessor.GetProperty("componentType").GetInt32();
        var jointWidth = jointType switch { 5121 => 1, 5123 => 2, _ => 0 };
        var weightWidth = weightType switch { 5121 => 1, 5123 => 2, 5126 => 4, _ => 0 };
        if (jointWidth == 0 || weightWidth == 0 ||
            jointAccessor.GetProperty("type").GetString() != "VEC4" || weightAccessor.GetProperty("type").GetString() != "VEC4" ||
            (weightType != 5126 && (!weightAccessor.TryGetProperty("normalized", out var normalized) || normalized.ValueKind != JsonValueKind.True)))
            throw new InvalidDataException("The skin weights or joint indices use an unsupported accessor format.");
        var joints = getAccessor(jointIndex, jointWidth * 4, jointType);
        var weights = getAccessor(weightIndex, weightWidth * 4, weightType);
        if (joints.Count != vertices || weights.Count != vertices)
            throw new InvalidDataException("Skin weights and joint indices must match the vertex count.");
        return new Weights(joints, weights, jointWidth, weightWidth);
    }

    internal int[]? ReadInfluences(JsonElement node, JsonElement attributes, int vertexCount, IEnumerable<int> renderedIndices)
    {
        try
        {
            if (Binding(node) is not { } binding) return [];
            if (ReadWeights(attributes, 0, vertexCount) is not { } first) return [];
            var second = ReadWeights(attributes, 1, vertexCount);
            var visited = new BitArray(vertexCount);
            var result = new HashSet<int>();
            foreach (var vertex in renderedIndices)
            {
                if (visited[vertex]) continue;
                visited[vertex] = true;
                first.AddInfluences(vertex, binding.Joints, result);
                second?.AddInfluences(vertex, binding.Joints, result);
            }
            return result.ToArray();
        }
        catch (Exception issue) when (issue is InvalidDataException or KeyNotFoundException
            or ArgumentOutOfRangeException or IndexOutOfRangeException or InvalidOperationException)
        {
            // Some models can still render without decoding their skin attributes.
            return null;
        }
    }

    private Matrix3D World(int index, int depth)
    {
        if (index < 0 || index >= parents.Length || depth > 256)
            throw new InvalidDataException("A palette joint has an invalid or cyclic hierarchy.");
        if (jointWorld[index] is { } saved) return saved;
        var matrix = GltfModels.NodeTransform(nodes[index]);
        var parent = parents[index];
        if (parent >= 0) matrix.Append(World(parent, depth + 1));
        jointWorld[index] = matrix;
        return matrix;
    }

    private static Matrix3D ReadMatrix(ReadOnlySpan<byte> bytes)
    {
        Span<double> matrix = stackalloc double[16];
        for (int element = 0; element < matrix.Length; element++)
            matrix[element] = BinaryPrimitives.ReadSingleLittleEndian(bytes[(element * 4)..]);
        return new Matrix3D(matrix[0], matrix[1], matrix[2], matrix[3], matrix[4], matrix[5], matrix[6], matrix[7],
            matrix[8], matrix[9], matrix[10], matrix[11], matrix[12], matrix[13], matrix[14], matrix[15]);
    }
}
