using System.Buffers.Binary;
using System.IO;
using System.Numerics;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class GltfAnimationKeyEdit
{
    internal const string OriginalAccessorProperty = "slySdkOriginalTranslationAccessor";
    private const string BufferMarker = "slySdkTranslationKeyBuffer";

    internal static byte[] WriteTranslation(byte[] model, int clipIndex, GltfAnimation.Channel track, int key, Vector4 value)
    {
        if (track.Path != GltfAnimation.ChannelPath.Translation || key < 0 || key >= track.Values.Length
            || !float.IsFinite(value.X) || !float.IsFinite(value.Y) || !float.IsFinite(value.Z))
            throw new InvalidDataException("This translation key cannot be edited.");
        var root = GltfMaterialEdit.ReadDocument(model, out var jsonLength);
        var clips = root["animations"]!.AsArray();
        var clip = clips[clipIndex]!.AsObject();
        var channels = clip["channels"]!.AsArray();
        var channel = channels.OfType<JsonObject>().Single(entry =>
            Int(entry["target"]?["node"]) == track.Node && entry["target"]?["path"]?.GetValue<string>() == "translation");
        var samplers = clip["samplers"]!.AsArray();
        var samplerIndex = Int(channel["sampler"]);
        var sampler = samplers[samplerIndex]!.AsObject();
        var output = Int(sampler["output"]);
        if (output != track.OutputAccessor)
            throw new InvalidDataException("The selected animation track has changed. Reopen the clip before editing.");
        if (channel["extras"] is null) channel["extras"] = new JsonObject();
        if (channel["extras"] is not JsonObject extras)
            throw new InvalidDataException("The animation channel already contains a non-object extras value.");

        var accessors = root["accessors"]!.AsArray();
        var views = root["bufferViews"]!.AsArray();
        var buffers = root["buffers"]!.AsArray();
        var current = accessors[output]!.AsObject();
        var view = Int(current["bufferView"]);
        var buffer = Int(views[view]?["buffer"]);
        var encoded = PackKeys(track.Values, key, value, out var minimum, out var maximum);
        var uri = "data:application/octet-stream;base64," + Convert.ToBase64String(encoded);

        if (track.OriginalAccessor is not null && buffers[buffer]?["extras"] is JsonObject marker
            && marker[BufferMarker]?.GetValue<bool>() == true
            && channels.OfType<JsonObject>().Count(entry => Int(entry["sampler"]) == samplerIndex) == 1
            && clips.OfType<JsonObject>().SelectMany(entry => entry["samplers"]!.AsArray().OfType<JsonObject>())
                .Count(entry => Int(entry["output"]) == output || Int(entry["input"]) == output) == 1
            && accessors.OfType<JsonObject>().Count(entry => Int(entry["bufferView"]) == view) == 1
            && views.OfType<JsonObject>().Count(entry => Int(entry["buffer"]) == buffer) == 1)
        {
            buffers[buffer]!["uri"] = uri;
            current["min"] = minimum;
            current["max"] = maximum;
        }
        else
        {
            // The input accessor and other channels keep their original samplers and buffers.
            var editedSampler = sampler.DeepClone().AsObject();
            editedSampler["output"] = accessors.Count;
            channel["sampler"] = samplers.Count;
            extras[OriginalAccessorProperty] = track.OriginalAccessor ?? output;
            samplers.Add(editedSampler);
            accessors.Add(new JsonObject
            {
                ["bufferView"] = views.Count,
                ["componentType"] = 5126,
                ["count"] = track.Values.Length,
                ["type"] = "VEC3",
                ["min"] = minimum,
                ["max"] = maximum
            });
            views.Add(new JsonObject { ["buffer"] = buffers.Count, ["byteLength"] = encoded.Length });
            buffers.Add(new JsonObject
            {
                ["byteLength"] = encoded.Length,
                ["uri"] = uri,
                ["extras"] = new JsonObject { [BufferMarker] = true }
            });
        }
        return GltfMaterialEdit.WriteDocument(model, jsonLength, root);
    }

    private static byte[] PackKeys(Vector4[] values, int key, Vector4 replacement, out JsonArray minimum, out JsonArray maximum)
    {
        var data = new byte[checked(values.Length * 12)];
        var min = new Vector4(float.PositiveInfinity);
        var max = new Vector4(float.NegativeInfinity);
        for (int sample = 0; sample < values.Length; sample++)
        {
            var value = sample == key ? replacement : values[sample];
            min = Vector4.Min(min, value);
            max = Vector4.Max(max, value);
            var bytes = data.AsSpan(sample * 12, 12);
            BinaryPrimitives.WriteSingleLittleEndian(bytes, value.X);
            BinaryPrimitives.WriteSingleLittleEndian(bytes[4..], value.Y);
            BinaryPrimitives.WriteSingleLittleEndian(bytes[8..], value.Z);
        }
        minimum = new JsonArray(min.X, min.Y, min.Z);
        maximum = new JsonArray(max.X, max.Y, max.Z);
        return data;
    }

    private static int Int(JsonNode? node) => node is JsonValue value && value.TryGetValue<int>(out var number) ? number : -1;
}
