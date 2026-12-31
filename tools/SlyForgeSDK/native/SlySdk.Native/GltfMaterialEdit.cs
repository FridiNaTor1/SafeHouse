using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Media;

namespace SlySdk.Native;

internal static class GltfMaterialEdit
{
    internal static byte[] Update(byte[] document, int materialIndex, Color? color, byte[]? png)
    {
        var root = ReadDocument(document, out var oldJsonSize);
        EditMaterial(root, materialIndex, color, png);
        return WriteDocument(document, oldJsonSize, root);
    }

    internal static byte[] AttachPngs(byte[] document, IReadOnlyList<ModelBuilderPart> parts)
    {
        if (!parts.Any(part => part.Png is not null)) return document;
        var root = ReadDocument(document, out var oldJsonSize);
        for (int index = 0; index < parts.Count; index++)
            if (parts[index].Png is { } png) EditMaterial(root, index, null, png);
        return WriteDocument(document, oldJsonSize, root);
    }

    private static void EditMaterial(JsonObject root, int materialIndex, Color? color, byte[]? png)
    {
        var definition = root["materials"]![materialIndex]!.AsObject();
        if (definition["pbrMetallicRoughness"] is null) definition["pbrMetallicRoughness"] = new JsonObject();
        var pbr = definition["pbrMetallicRoughness"]!.AsObject();
        if (color is { } tint)
            pbr["baseColorFactor"] = new JsonArray(tint.ScR, tint.ScG, tint.ScB, tint.ScA);
        if (png is not null)
        {
            if (root["images"] is null) root["images"] = new JsonArray();
            if (root["textures"] is null) root["textures"] = new JsonArray();
            var images = root["images"]!.AsArray();
            var textures = root["textures"]!.AsArray();
            var binding = pbr["baseColorTexture"] as JsonObject;
            if (binding is null)
            {
                binding = new JsonObject();
                pbr["baseColorTexture"] = binding;
            }
            int? sampler = binding["index"] is JsonNode index
                ? textures[index.GetValue<int>()]?["sampler"]?.GetValue<int>() : null;
            var uri = "data:image/png;base64," + Convert.ToBase64String(png);
            int source = Enumerable.Range(0, images.Count).FirstOrDefault(
                position => images[position]?["uri"]?.GetValue<string>() == uri, -1);
            if (source < 0)
            {
                source = images.Count;
                images.Add(new JsonObject { ["uri"] = uri });
            }
            int slot = Enumerable.Range(0, textures.Count).FirstOrDefault(position =>
                textures[position]?["source"]?.GetValue<int>() == source
                && textures[position]?["sampler"]?.GetValue<int>() == sampler
                && textures[position]?["extensions"] is null, -1);
            if (slot < 0)
            {
                slot = textures.Count;
                var texture = new JsonObject { ["source"] = source };
                if (sampler is int setting) texture["sampler"] = setting;
                textures.Add(texture);
            }
            binding["index"] = slot;
        }
    }

    internal static byte[] MoveJoint(byte[] document, int nodeIndex, System.Windows.Media.Media3D.Point3D position)
    {
        var root = ReadDocument(document, out var oldJsonSize);
        var node = root["nodes"]![nodeIndex]!.AsObject();
        if (node["matrix"] is JsonArray matrix)
        {
            matrix[12] = position.X;
            matrix[13] = position.Y;
            matrix[14] = position.Z;
        }
        else node["translation"] = new JsonArray(position.X, position.Y, position.Z);
        return WritePose(document, oldJsonSize, root);
    }

    // Sample exactly the same TRS channels as the editor. No key buffers or inverse binds are changed.
    internal static byte[] FreezeFrame(byte[] document, GltfAnimation.Clip clip, double seconds)
    {
        if (clip.Error is not null || !double.IsFinite(seconds) || seconds < 0 || seconds > clip.Duration)
            throw new InvalidDataException("Select a valid clip frame.");
        var root = ReadDocument(document, out var oldJsonSize);
        foreach (var channel in clip.Channels)
        {
            var node = root["nodes"]![channel.Node]!.AsObject();
            var value = channel.At(seconds);
            var key = channel.Path.ToString().ToLowerInvariant();
            node[key] = channel.Path == GltfAnimation.ChannelPath.Rotation
                ? new JsonArray(value.X, value.Y, value.Z, value.W)
                : new JsonArray(value.X, value.Y, value.Z);
        }
        return WritePose(document, oldJsonSize, root);
    }

    private static byte[] WritePose(byte[] document, int oldJsonSize, JsonObject root)
    {
        if (root["extras"] is null) root["extras"] = new JsonObject();
        if (root["extras"] is not JsonObject extras) throw new InvalidDataException("The GLB has unsupported root extras.");
        extras["slySdkRigPose"] = true;
        return WriteDocument(document, oldJsonSize, root);
    }

    internal const int MaxDocumentBytes = 128 * 1024 * 1024;
    private static JsonObject ParseRoot(ReadOnlySpan<byte> json) =>
        JsonNode.Parse(json) as JsonObject ?? throw new InvalidDataException("A glTF document must have a JSON object at its root.");

    internal static JsonObject ReadDocument(byte[] document, out int jsonSize)
    {
        if (document.Length is < 20 or > MaxDocumentBytes || !document.AsSpan().StartsWith("glTF"u8) ||
            BinaryPrimitives.ReadInt32LittleEndian(document.AsSpan(4, 4)) != 2 ||
            BinaryPrimitives.ReadInt32LittleEndian(document.AsSpan(8, 4)) != document.Length ||
            !document.AsSpan(16, 4).SequenceEqual("JSON"u8))
            throw new InvalidDataException("Invalid binary glTF (.glb).");
        jsonSize = BinaryPrimitives.ReadInt32LittleEndian(document.AsSpan(12, 4));
        if (jsonSize <= 0 || jsonSize % 4 != 0 || jsonSize > document.Length - 20)
            throw new InvalidDataException("Invalid GLB JSON chunk.");
        return ParseRoot(document.AsSpan(20, jsonSize));
    }

    internal static byte[] WriteDocument(byte[] document, int oldJsonSize, JsonObject root)
    {
        var json = JsonSerializer.SerializeToUtf8Bytes(root);
        var padded = checked((json.Length + 3) & ~3);
        var length = checked(document.Length - oldJsonSize + padded);
        if (length > MaxDocumentBytes)
            throw new InvalidDataException("The edited GLB exceeds 128 MB.");
        var output = new byte[length];
        document.AsSpan(0, 20).CopyTo(output);
        BinaryPrimitives.WriteInt32LittleEndian(output.AsSpan(8, 4), length);
        BinaryPrimitives.WriteInt32LittleEndian(output.AsSpan(12, 4), padded);
        output.AsSpan(20, padded).Fill(0x20);
        json.CopyTo(output.AsSpan(20));
        document.AsSpan(20 + oldJsonSize).CopyTo(output.AsSpan(20 + padded));
        return output;
    }

    internal static byte[] EmbedGltf(byte[] data, Func<string, byte[]>? sidecar)
    {
        if (data.Length > MaxDocumentBytes) throw new InvalidDataException("The glTF exceeds 128 MiB.");
        var root = ParseRoot(data);
        long encoded = 0;
        foreach (var group in new[] { "buffers", "images" })
        {
            if (root[group] is not JsonArray entries) continue;
            foreach (var entry in entries.OfType<JsonObject>())
            {
                if (entry["uri"]?.GetValue<string>() is not { } uri || uri.StartsWith("data:", StringComparison.OrdinalIgnoreCase)) continue;
                var bytes = sidecar?.Invoke(uri) ?? throw new InvalidDataException($"Missing glTF asset: {uri}");
                encoded += 4 * ((bytes.LongLength + 2) / 3);
                if (encoded > MaxDocumentBytes - 20)
                    throw new InvalidDataException("The embedded glTF resources exceed 128 MiB.");
                var type = group == "buffers" ? "application/octet-stream"
                    : bytes.AsSpan().StartsWith(new byte[] { 137, 80, 78, 71 }) ? "image/png" : "image/jpeg";
                entry["uri"] = $"data:{type};base64,{Convert.ToBase64String(bytes)}";
            }
        }
        var json = JsonSerializer.SerializeToUtf8Bytes(root);
        var padded = checked((json.Length + 3) & ~3);
        if (padded > MaxDocumentBytes - 20) throw new InvalidDataException("The edited GLB exceeds 128 MB.");
        var document = new byte[20 + padded];
        "glTF"u8.CopyTo(document);
        BinaryPrimitives.WriteInt32LittleEndian(document.AsSpan(4, 4), 2);
        BinaryPrimitives.WriteInt32LittleEndian(document.AsSpan(8, 4), document.Length);
        BinaryPrimitives.WriteInt32LittleEndian(document.AsSpan(12, 4), padded);
        "JSON"u8.CopyTo(document.AsSpan(16));
        document.AsSpan(20).Fill(0x20);
        json.CopyTo(document.AsSpan(20));
        return document;
    }
}
