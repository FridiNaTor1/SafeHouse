using System.Buffers.Binary;
using System.IO;
using System.Numerics;
using System.Text.Json;
using System.Windows.Media.Media3D;
using Quaternion = System.Windows.Media.Media3D.Quaternion;

namespace SlySdk.Native;

internal sealed class GltfAnimation
{
    internal const int MaxPreviewVertices = 150_000;

    internal enum ChannelPath { Translation, Rotation, Scale }

    internal sealed record Channel(int Node, ChannelPath Path, bool Step, int OutputAccessor,
        double[] Times, Vector4[] Values, int? OriginalAccessor, Vector4[]? OriginalValues)
    {
        // Keep the floats read from the accessor. Re-normalizing an untouched quaternion on
        // every write can shift it by an ulp, even when only a different key was edited.
        internal Vector4[]? RotationInputs { get; init; }
        internal Vector4[] Stored => RotationInputs ?? Values;

        internal Vector4 At(double time)
        {
            var index = Array.BinarySearch(Times, time);
            if (index >= 0) return Values[index];
            var next = ~index;
            if (next == 0) return Values[0];
            if (next == Times.Length || Step) return Values[next - 1];
            var weight = (time - Times[next - 1]) / (Times[next] - Times[next - 1]);
            if (Path != ChannelPath.Rotation) return Vector4.Lerp(Values[next - 1], Values[next], (float)weight);
            var rotation = Quaternion.Slerp(ToRotation(Values[next - 1]), ToRotation(Values[next]), weight);
            return new Vector4((float)rotation.X, (float)rotation.Y, (float)rotation.Z, (float)rotation.W);
        }
    }

    internal sealed record Clip(string Name, double Duration, Channel[] Channels, string? Error = null);
    internal sealed record Frame(Point3DCollection[] Positions, Matrix3D[] WorldTransforms);

    private readonly record struct Transform(Matrix3D? Matrix, Vector3D Translation, Quaternion Rotation, Vector3D Scale)
    {
        internal static Transform Read(JsonElement node)
        {
            var matrix = node.TryGetProperty("matrix", out _) ? GltfModels.NodeTransform(node) : (Matrix3D?)null;
            var translation = node.TryGetProperty("translation", out var t) ? Vector(t) : new Vector3D();
            var rotation = node.TryGetProperty("rotation", out var r)
                ? new Quaternion(r[0].GetDouble(), r[1].GetDouble(), r[2].GetDouble(), r[3].GetDouble()) : Quaternion.Identity;
            var scale = node.TryGetProperty("scale", out var s) ? Vector(s) : new Vector3D(1, 1, 1);
            return new Transform(matrix, translation, rotation, scale);

            static Vector3D Vector(JsonElement value) => new(value[0].GetDouble(), value[1].GetDouble(), value[2].GetDouble());
        }

        internal Matrix3D LocalMatrix()
        {
            if (Matrix is { } fixedMatrix) return fixedMatrix;
            var matrix = Matrix3D.Identity;
            matrix.Scale(Scale);
            matrix.Rotate(Rotation);
            matrix.Translate(Translation);
            return matrix;
        }
    }

    private sealed record Mesh(GltfModels.Part Part, int Node, Point3D[] Positions,
        GltfSkinning.SkinBinding? Binding, GltfSkinning.Weights? First, GltfSkinning.Weights? Second);

    private readonly int[] parents;
    private readonly Transform[] transforms;
    private readonly List<Mesh> meshes = [];

    internal Clip[] Clips { get; }
    // The animation hierarchy includes transform-only nodes hidden from the editor tree.
    internal int ParentOf(int node) => parents[node];
    internal IEnumerable<GltfModels.Part> Parts => meshes.Select(mesh => mesh.Part);

    // Original clips can start with helper channels that do not deform any rendered vertex.
    // Prefer a keyed joint with real weights. A keyed ancestor can move a weighted child too.
    // This is a selection hint only, without modifying, removing or reordering any channel.
    internal Channel FirstSkinChannel(Clip clip)
    {
        if (clip.Channels.Length == 0) throw new InvalidDataException("Empty clip.");
        var weighted = new HashSet<int>();
        foreach (var mesh in meshes)
        {
            if (mesh.Binding is not { } binding || mesh.First is not { } first) continue;
            var visited = new bool[mesh.Positions.Length];
            foreach (int vertex in mesh.Part.Geometry.TriangleIndices)
            {
                if (visited[vertex]) continue;
                visited[vertex] = true;
                first.AddInfluences(vertex,binding.Joints,weighted);
                mesh.Second?.AddInfluences(vertex,binding.Joints,weighted);
            }
        }
        if (clip.Channels.FirstOrDefault(c => weighted.Contains(c.Node)) is { } direct) return direct;
        var ancestors = new HashSet<int>();
        foreach (var node in weighted)
            for (int p = parents[node]; p >= 0 && ancestors.Add(p); p = parents[p]) { }
        return clip.Channels.FirstOrDefault(c => ancestors.Contains(c.Node)) ?? clip.Channels[0];
    }

    internal GltfAnimation(JsonElement nodes, JsonElement animations, JsonElement accessors,
        Func<int, int, int, GltfSkinning.AccessorView> getAccessor)
    {
        parents = GltfSkinning.ReadParents(nodes);
        transforms = nodes.EnumerateArray().Select(Transform.Read).ToArray();
        Clips = animations.EnumerateArray().Select(ReadClip).ToArray();

        Clip ReadClip(JsonElement definition, int index)
        {
            var name = definition.TryGetProperty("name", out var label) ? label.GetString() : null;
            name ??= $"Clip {index + 1}";
            var channels = new List<Channel>();
            var timeSamples = 0;
            var targets = new HashSet<(int, ChannelPath)>();
            double duration = 0;
            try
            {
                var samplers = definition.GetProperty("samplers");
                foreach (var channel in definition.GetProperty("channels").EnumerateArray())
                {
                    if (channels.Count >= 4_096) throw new InvalidDataException("This clip contains too many animation channels.");
                    var target = channel.GetProperty("target");
                    if (!target.TryGetProperty("node", out var joint))
                        throw new InvalidDataException("Animation preview requires a TRS target node.");
                    var node = joint.GetInt32();
                    if (node < 0 || node >= transforms.Length || transforms[node].Matrix is not null)
                        throw new InvalidDataException("Animation preview requires a TRS target node.");
                    var path = target.GetProperty("path").GetString() switch
                    {
                        "translation" => ChannelPath.Translation,
                        "rotation" => ChannelPath.Rotation,
                        "scale" => ChannelPath.Scale,
                        var unsupported => throw new InvalidDataException($"Animation path {unsupported} is unsupported in preview.")
                    };
                    if (!targets.Add((node, path))) throw new InvalidDataException("A clip contains duplicate target channels.");
                    var sampler = samplers[channel.GetProperty("sampler").GetInt32()];
                    var interpolation = sampler.TryGetProperty("interpolation", out var mode) ? mode.GetString() : "LINEAR";
                    if (interpolation is not ("LINEAR" or "STEP"))
                        throw new InvalidDataException($"Animation interpolation {interpolation} is unsupported in preview.");
                    var input = sampler.GetProperty("input").GetInt32();
                    var output = sampler.GetProperty("output").GetInt32();
                    var rotation = path == ChannelPath.Rotation;
                    var width = rotation ? 16 : 12;
                    if (accessors[input].GetProperty("type").GetString() != "SCALAR"
                        || accessors[output].GetProperty("type").GetString() != (rotation ? "VEC4" : "VEC3"))
                        throw new InvalidDataException("Animation sample accessors have an incorrect shape.");
                    var timeSource = getAccessor(input, 4, 5126);
                    var valueSource = getAccessor(output, width, 5126);
                    timeSamples = checked(timeSamples + timeSource.Count);
                    if (timeSource.Count <= 0 || timeSource.Count != valueSource.Count || timeSamples > 500_000)
                        throw new InvalidDataException("Animation sample counts are invalid or exceed the preview limit.");

                    var times = new double[timeSource.Count];
                    var values = new Vector4[times.Length];
                    var inputs = rotation ? new Vector4[times.Length] : null;
                    for (int sample = 0; sample < times.Length; sample++)
                    {
                        var time = Float(timeSource.Row(sample, 4));
                        if (!float.IsFinite(time) || time < 0 || (sample > 0 && times[sample - 1] >= time))
                            throw new InvalidDataException("Animation keyframe times must be finite and increasing.");
                        times[sample] = time;
                        var row = valueSource.Row(sample, width);
                        var value = new Vector4(Float(row), Float(row[4..]), Float(row[8..]), rotation ? Float(row[12..]) : 0);
                        if (!float.IsFinite(value.X) || !float.IsFinite(value.Y) || !float.IsFinite(value.Z) || !float.IsFinite(value.W))
                            throw new InvalidDataException("Animation keyframe values must be finite.");
                        if (rotation)
                        {
                            inputs![sample] = value;
                            var length = value.Length();
                            if (!float.IsFinite(length) || length < 1E-8f)
                                throw new InvalidDataException("An animation rotation has no valid quaternion.");
                            value /= length;
                        }
                        values[sample] = value;
                    }

                    duration = Math.Max(duration, times[^1]);
                    var original = ReadOriginal(channel, output, path, interpolation == "STEP", times);
                    channels.Add(new Channel(node, path, interpolation == "STEP", output, times, values, original?.Accessor, original?.Values)
                        { RotationInputs = inputs });
                }
                if (channels.Count == 0 || duration <= 0) throw new InvalidDataException("This clip has no playable duration.");
                return new Clip(name, duration, channels.ToArray());
            }
            catch (Exception issue) when (issue is InvalidDataException or ArgumentException or IndexOutOfRangeException
                or InvalidOperationException or KeyNotFoundException or OverflowException)
            {
                return new Clip(name, 0, [], issue.Message);
            }
        }

        (int Accessor, Vector4[] Values)? ReadOriginal(JsonElement channel, int output, ChannelPath path, bool step, double[] times)
        {
            if (!channel.TryGetProperty("extras", out var extra) || extra.ValueKind != JsonValueKind.Object
                || !extra.TryGetProperty(GltfAnimationKeyEdit.OriginalAccessorProperty(path), out var accessor)
                || accessor.ValueKind != JsonValueKind.Number || !accessor.TryGetInt32(out var ordinal)
                || ordinal < 0 || ordinal >= accessors.GetArrayLength() || ordinal == output)
                return null;
            try
            {
                var rotation = path == ChannelPath.Rotation;
                var width = rotation ? 16 : 12;
                if (accessors[ordinal].GetProperty("type").GetString() != (rotation ? "VEC4" : "VEC3")) return null;
                var source = getAccessor(ordinal, width, 5126);
                double[] originalTimes = times;
                if (extra.TryGetProperty(GltfAnimationKeyEdit.OriginalTimeAccessorProperty, out var input))
                {
                    if (!input.TryGetInt32(out var inputOrdinal) || inputOrdinal < 0 || inputOrdinal >= accessors.GetArrayLength()
                        || accessors[inputOrdinal].GetProperty("type").GetString() != "SCALAR") return null;
                    var originalInput = getAccessor(inputOrdinal, 4, 5126);
                    if (originalInput.Count != source.Count || originalInput.Count is < 1 or > 500_000) return null;
                    originalTimes = new double[source.Count];
                    for (int key = 0; key < originalTimes.Length; key++)
                    {
                        var time = Float(originalInput.Row(key, 4));
                        if (!float.IsFinite(time) || time < 0 || (key > 0 && originalTimes[key - 1] >= time)) return null;
                        originalTimes[key] = time;
                    }
                }
                if (source.Count != originalTimes.Length) return null;
                var original = new Vector4[source.Count];
                for (int key = 0; key < original.Length; key++)
                {
                    var sample = source.Row(key, width);
                    var value = new Vector4(Float(sample), Float(sample[4..]), Float(sample[8..]), rotation ? Float(sample[12..]) : 0);
                    if (!float.IsFinite(value.X) || !float.IsFinite(value.Y) || !float.IsFinite(value.Z) || !float.IsFinite(value.W))
                        return null;
                    if (rotation)
                    {
                        var length = value.Length();
                        if (!float.IsFinite(length) || length < 1E-8f) return null;
                        value /= length;
                    }
                    original[key] = value;
                }
                if (ReferenceEquals(originalTimes, times)) return (ordinal, original);
                var originalTrack = new Channel(0, path, step, ordinal, originalTimes, original, null, null);
                return (ordinal, times.Select(originalTrack.At).ToArray());
            }
            catch (Exception issue) when (issue is InvalidDataException or ArgumentException or IndexOutOfRangeException
                or InvalidOperationException or KeyNotFoundException or OverflowException) { return null; }
        }
    }

    internal void AddMesh(GltfModels.Part part, int node, Point3D[] positions, GltfSkinning.SkinBinding? binding,
        GltfSkinning.Weights? first, GltfSkinning.Weights? second) => meshes.Add(new Mesh(part, node, positions, binding, first, second));

    internal Frame Sample(Clip clip, double time, Channel? preview = null, Vector4 previewValue = default,
        bool transformsOnly = false)
    {
        var local = (Transform[])transforms.Clone();
        time = Math.Clamp(time, 0, clip.Duration);
        foreach (var channel in clip.Channels)
        {
            var value = ReferenceEquals(channel, preview) ? previewValue : channel.At(time);
            var transform = local[channel.Node];
            local[channel.Node] = channel.Path switch
            {
                ChannelPath.Translation => transform with { Translation = ToVector(value) },
                ChannelPath.Rotation => transform with { Rotation = ToRotation(value) },
                ChannelPath.Scale => transform with { Scale = ToVector(value) },
                _ => throw new InvalidDataException("Unrecognised animation channel.")
            };
        }

        var world = new Matrix3D[local.Length];
        var computed = new bool[local.Length];
        for (int node = 0; node < local.Length; node++) ResolveWorld(node, 0);
        if (transformsOnly) return new Frame([], world);
        var palettes = new Dictionary<GltfSkinning.SkinBinding, Matrix3D[]>();
        var geometry = new Point3DCollection[meshes.Count];
        for (int index = 0; index < meshes.Count; index++)
        {
            var mesh = meshes[index];
            Matrix3D[]? palette = null;
            if (mesh.Binding is { } binding && !palettes.TryGetValue(binding, out palette))
                palettes[binding] = palette = binding.Palette(joint => world[joint]);
            var points = new Point3DCollection(mesh.Positions.Length);
            for (int vertex = 0; vertex < mesh.Positions.Length; vertex++)
                points.Add(GltfSkinning.TransformVertex(mesh.Positions[vertex], world[mesh.Node], palette,
                    mesh.First, mesh.Second, vertex));
            points.Freeze();
            geometry[index] = points;
        }
        return new Frame(geometry, world);

        Matrix3D ResolveWorld(int node, int depth)
        {
            if (depth > 256) throw new InvalidDataException("Invalid animation node hierarchy.");
            if (computed[node]) return world[node];
            var matrix = local[node].LocalMatrix();
            if (parents[node] is >= 0 and var parent) matrix.Append(ResolveWorld(parent, depth + 1));
            computed[node] = true;
            return world[node] = matrix;
        }
    }

    private static float Float(ReadOnlySpan<byte> bytes) => BinaryPrimitives.ReadSingleLittleEndian(bytes);
    private static Vector3D ToVector(Vector4 value) => new(value.X, value.Y, value.Z);
    private static Quaternion ToRotation(Vector4 value) => new(value.X, value.Y, value.Z, value.W);
}
