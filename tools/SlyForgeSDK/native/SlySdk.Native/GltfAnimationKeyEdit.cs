using System.Buffers.Binary;
using System.IO;
using System.Numerics;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class GltfAnimationKeyEdit
{
    internal const string OriginalTimeAccessorProperty = "slySdkOriginalKeyTimeAccessor";
    private const string BufferMarker = "slySdkAnimationKeyBuffer";
    private const string LegacyBufferMarker = "slySdkTranslationKeyBuffer";

    internal static string OriginalAccessorProperty(GltfAnimation.ChannelPath path) =>
        $"slySdkOriginal{path}Accessor";

    internal static byte[] WriteKey(byte[] model, int clipIndex, GltfAnimation.Channel track, int key, Vector4 value,
        float? insertTime = null)
    {
        var rotation = track.Path == GltfAnimation.ChannelPath.Rotation;
        if (!float.IsFinite(value.X) || !float.IsFinite(value.Y) || !float.IsFinite(value.Z)
            || (insertTime is null && (key < 0 || key >= track.Values.Length)))
            throw new InvalidDataException("This animation key cannot be edited.");
        if (rotation)
        {
            var length = value.Length();
            if (!float.IsFinite(length) || length < 1E-8f)
                throw new InvalidDataException("Enter a non-zero, finite rotation quaternion (X, Y, Z, W).");
            value /= length;
        }

        var times = track.Times;
        var values = (Vector4[])track.Stored.Clone();
        bool inserted = false;
        if (insertTime is float time)
        {
            if (!float.IsFinite(time) || time < 0)
                throw new InvalidDataException("The animation key needs a finite, non-negative time.");
            key = Array.BinarySearch(times, (double)time);
            if (key < 0)
            {
                key = ~key;
                times = [.. times[..key], time, .. times[key..]];
                values = [.. values[..key], value, .. values[key..]];
                inserted = true;
            }
        }
        values[key] = value;

        return WriteTrack(model, clipIndex, track, times, values, inserted);
    }

    internal static byte[] DuplicateClip(byte[] model, int clipIndex, string name)
    {
        var root = GltfMaterialEdit.ReadDocument(model, out var length);
        var clips = root["animations"]!.AsArray();
        if ((uint)clipIndex >= clips.Count || string.IsNullOrWhiteSpace(name) || name.Length > 96 ||
            clips.Any(c => string.Equals(c?["name"]?.GetValue<string>(), name, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException("A new clip must have a unique name.");
        var copy = clips[clipIndex]!.DeepClone().AsObject();
        copy["name"] = name;
        // A copy becomes a new project motion even when it shares its input samples.
        if (copy["extras"] is null) copy["extras"] = new JsonObject();
        if (copy["extras"] is JsonObject metadata) metadata["slyForgeCategory"] = "custom";
        // Samples are shared until first write. Restore should use the snapshot at duplication.
        foreach (var channel in copy["channels"]!.AsArray())
            if (channel?["extras"] is JsonObject extras)
            {
                extras.Remove(OriginalTimeAccessorProperty);
                foreach (var path in Enum.GetValues<GltfAnimation.ChannelPath>())
                    extras.Remove(OriginalAccessorProperty(path));
            }
        clips.Add(copy);
        return GltfMaterialEdit.WriteDocument(model, length, root);
    }

    internal static byte[] MoveKey(byte[] model, int clipIndex, GltfAnimation.Channel track, int key, float time)
    {
        if ((uint)key >= track.Times.Length || !float.IsFinite(time) || time < 0 ||
            (key > 0 && track.Times[key - 1] >= time) ||
            (key + 1 < track.Times.Length && track.Times[key + 1] <= time))
            throw new InvalidDataException("A key must stay between its neighbours.");
        var times = (double[])track.Times.Clone();
        times[key] = time;
        return WriteTrack(model, clipIndex, track, times, track.Stored, true);
    }

    internal static byte[] DeleteKey(byte[] model, int clipIndex, GltfAnimation.Channel track, int key)
    {
        if ((uint)key >= track.Times.Length || track.Times.Length <= 1)
            throw new InvalidDataException("A channel must retain at least one key.");
        return WriteTrack(model, clipIndex, track,
            [.. track.Times[..key], .. track.Times[(key + 1)..]],
            [.. track.Stored[..key], .. track.Stored[(key + 1)..]], true);
    }

    internal static byte[] WriteTrack(byte[] model, int clipIndex, GltfAnimation.Channel track,
        double[] times, Vector4[] values, bool timingChanged)
    {
        var rotation = track.Path == GltfAnimation.ChannelPath.Rotation;
        var root = GltfMaterialEdit.ReadDocument(model, out var jsonLength);
        var clips = root["animations"]!.AsArray();
        var clip = clips[clipIndex]!.AsObject();
        var channels = clip["channels"]!.AsArray();
        var channel = channels.OfType<JsonObject>().Single(entry =>
            Int(entry["target"]?["node"]) == track.Node
            && entry["target"]?["path"]?.GetValue<string>() == track.Path.ToString().ToLowerInvariant());
        var samplers = clip["samplers"]!.AsArray();
        var samplerIndex = Int(channel["sampler"]);
        var sampler = samplers[samplerIndex]!.AsObject();
        var output = Int(sampler["output"]);
        var input = Int(sampler["input"]);
        if (output != track.OutputAccessor)
            throw new InvalidDataException("The selected animation track has changed. Reopen the clip before editing.");
        if (channel["extras"] is null) channel["extras"] = new JsonObject();
        if (channel["extras"] is not JsonObject extras)
            throw new InvalidDataException("The animation channel already contains a non-object extras value.");

        var accessors = root["accessors"]!.AsArray();
        var views = root["bufferViews"]!.AsArray();
        var buffers = root["buffers"]!.AsArray();
        var existingOwnSampler = track.OriginalAccessor.HasValue
            && channels.OfType<JsonObject>().Count(entry => Int(entry["sampler"]) == samplerIndex) == 1;
        if (!existingOwnSampler)
        {
            // The input accessor and other channels keep their original samplers and buffers.
            sampler = sampler.DeepClone().AsObject();
            channel["sampler"] = samplers.Count;
            samplers.Add(sampler);
        }

        extras[OriginalAccessorProperty(track.Path)] = track.OriginalAccessor ?? output;
        sampler["output"] = WriteSamples(values, rotation ? 4 : 3, existingOwnSampler ? output : null);
        if (timingChanged)
        {
            bool ownsInput = extras[OriginalTimeAccessorProperty] is not null && existingOwnSampler;
            extras[OriginalTimeAccessorProperty] ??= input;
            sampler["input"] = WriteSamples(times.Select(time => new Vector4((float)time, 0, 0, 0)).ToArray(),
                1, ownsInput ? input : null);
        }
        return GltfMaterialEdit.WriteDocument(model, jsonLength, root);

        int WriteSamples(Vector4[] samples, int width, int? reuse)
        {
            var encoded = PackKeys(samples, width, out var minimum, out var maximum);
            var uri = "data:application/octet-stream;base64," + Convert.ToBase64String(encoded);
            if (reuse is int existing && PrivateBuffer(existing) is { } location)
            {
                accessors[existing]!["count"] = samples.Length;
                accessors[existing]!["min"] = minimum;
                accessors[existing]!["max"] = maximum;
                views[location.View]!["byteLength"] = encoded.Length;
                buffers[location.Buffer]!["byteLength"] = encoded.Length;
                buffers[location.Buffer]!["uri"] = uri;
                return existing;
            }

            var accessor = accessors.Count;
            accessors.Add(new JsonObject
            {
                ["bufferView"] = views.Count, ["componentType"] = 5126, ["count"] = samples.Length,
                ["type"] = width == 1 ? "SCALAR" : $"VEC{width}", ["min"] = minimum, ["max"] = maximum
            });
            views.Add(new JsonObject { ["buffer"] = buffers.Count, ["byteLength"] = encoded.Length });
            buffers.Add(new JsonObject
            {
                ["byteLength"] = encoded.Length, ["uri"] = uri, ["extras"] = new JsonObject { [BufferMarker] = true }
            });
            return accessor;
        }

        (int View, int Buffer)? PrivateBuffer(int accessor)
        {
            var view = Int(accessors[accessor]?["bufferView"]);
            if (view < 0) return null;
            var buffer = Int(views[view]?["buffer"]);
            if (buffer < 0 || buffers[buffer]?["extras"] is not JsonObject marker
                || (marker[BufferMarker]?.GetValue<bool>() != true && marker[LegacyBufferMarker]?.GetValue<bool>() != true))
                return null;
            return clips.OfType<JsonObject>().SelectMany(entry => entry["samplers"]!.AsArray().OfType<JsonObject>())
                .Count(entry => Int(entry["output"]) == accessor || Int(entry["input"]) == accessor) == 1
                && accessors.OfType<JsonObject>().Count(entry => Int(entry["bufferView"]) == view) == 1
                && views.OfType<JsonObject>().Count(entry => Int(entry["buffer"]) == buffer) == 1
                ? (view, buffer) : null;
        }
    }

    internal static byte[] PackKeys(Vector4[] values, int components, out JsonArray minimum, out JsonArray maximum)
    {
        var width = components * 4;
        var data = new byte[checked(values.Length * width)];
        var min = new Vector4(float.PositiveInfinity);
        var max = new Vector4(float.NegativeInfinity);
        for (int sample = 0; sample < values.Length; sample++)
        {
            var value = values[sample];
            min = Vector4.Min(min, value);
            max = Vector4.Max(max, value);
            var bytes = data.AsSpan(sample * width, width);
            for (int component = 0; component < components; component++)
                BinaryPrimitives.WriteSingleLittleEndian(bytes[(component * 4)..], value[component]);
        }
        minimum = new JsonArray();
        maximum = new JsonArray();
        for (int component = 0; component < components; component++)
        {
            minimum.Add(min[component]);
            maximum.Add(max[component]);
        }
        return data;
    }

    private static int Int(JsonNode? node) => node is JsonValue value && value.TryGetValue<int>(out var number) ? number : -1;
}
