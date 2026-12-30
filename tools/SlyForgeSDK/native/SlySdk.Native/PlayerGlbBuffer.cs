using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class PlayerGlbBuffer
{
    private const int Limit = 128 * 1024 * 1024;
    private static int Align(int value) => (value + 3) & ~3;
    private static void Check(bool valid, string detail)
    {
        if (!valid) throw new InvalidDataException("Invalid player GLB: " + detail);
    }

    private static byte[] Decode(string uri, string type)
    {
        string prefix = "data:" + type + ";base64,";
        Check(uri.StartsWith(prefix, StringComparison.OrdinalIgnoreCase), "expected embedded " + type);
        try { return Convert.FromBase64String(uri[prefix.Length..]); }
        catch (FormatException e) { throw new InvalidDataException("Invalid GLB base64 data.", e); }
    }

    internal static byte[] Pack(byte[] model)
    {
        Check(model.Length is >= 20 and <= Limit && BinaryPrimitives.ReadInt32LittleEndian(model.AsSpan(4)) == 2
            && BinaryPrimitives.ReadInt32LittleEndian(model.AsSpan(8)) == model.Length, "header or size");
        var root = GltfMaterialEdit.ReadDocument(model, out int jsonSize);
        Check(jsonSize % 4 == 0, "JSON alignment");
        var bin = model.AsSpan(20 + jsonSize);
        if (!bin.IsEmpty) {
            Check(bin.Length >= 8 && bin.Length % 4 == 0 && bin.Slice(4, 4).SequenceEqual("BIN\0"u8)
                && BinaryPrimitives.ReadInt32LittleEndian(bin) == bin.Length - 8, "BIN chunk");
            bin = bin[8..];
        }
        var buffers = root["buffers"]?.AsArray() ?? throw new InvalidDataException("Missing GLB buffers.");
        var views = root["bufferViews"]?.AsArray() ?? new JsonArray();
        var images = root["images"]?.AsArray() ?? new JsonArray();
        Check(buffers.Count > 0, "empty buffers");
        bool repack = buffers.Count > 1 || buffers[0]?["uri"] != null || images.Any(i => i?["uri"] != null);
        using var output = new MemoryStream();
        int Append(ReadOnlySpan<byte> bytes)
        {
            int offset = Align((int)output.Length);
            Check(bytes.Length > 0 && bytes.Length <= Limit - offset, "BIN size");
            output.Position = offset;
            output.Write(bytes);
            return offset;
        }

        var offsets = new int[buffers.Count];
        var lengths = new int[buffers.Count];
        for (int i = 0; i < buffers.Count; i++) {
            var buffer = buffers[i] as JsonObject ?? throw new InvalidDataException("Invalid GLB buffer.");
            int length = lengths[i] = buffer["byteLength"]?.GetValue<int>() ?? 0;
            Check(length is > 0 and <= Limit, "buffer size");
            if (buffer["uri"]?.GetValue<string>() is string uri) {
                Check(i != 0 || bin.IsEmpty, "unexpected BIN chunk");
                var bytes = Decode(uri, uri.StartsWith("data:application/gltf-buffer;", StringComparison.OrdinalIgnoreCase)
                    ? "application/gltf-buffer" : "application/octet-stream");
                Check(bytes.Length == length, "buffer length mismatch");
                offsets[i] = Append(bytes);
            } else {
                Check(i == 0 && bin.Length - length is >= 0 and <= 3, "missing or mismatched BIN");
                if (repack) Append(bin[..length]);
            }
        }
        // Accessors and sparse indices are relative to their view. Only rebase the views.
        foreach (var item in views) {
            var view = item as JsonObject ?? throw new InvalidDataException("Invalid GLB buffer view.");
            int index = view["buffer"]?.GetValue<int>() ?? -1;
            int start = view["byteOffset"]?.GetValue<int>() ?? 0;
            int length = view["byteLength"]?.GetValue<int>() ?? 0;
            Check(index >= 0 && index < offsets.Length && start >= 0 && length > 0
                && start <= lengths[index] - length, "buffer view range");
            if (index != 0) {
                view["buffer"] = 0;
                view["byteOffset"] = offsets[index] + start;
            }
        }
        int originalViews = views.Count;
        foreach (var item in images) {
            var image = item as JsonObject ?? throw new InvalidDataException("Invalid GLB image.");
            if (image["uri"]?.GetValue<string>() is not string uri) {
                int view = image["bufferView"]?.GetValue<int>() ?? -1;
                Check(view >= 0 && view < originalViews, "image view range");
                continue;
            }
            Check(image["bufferView"] == null, "ambiguous image source");
            bool png = uri.StartsWith("data:image/png;", StringComparison.OrdinalIgnoreCase);
            string mime = png ? "image/png" : "image/jpeg";
            var bytes = Decode(uri, mime);
            Check(png ? bytes.AsSpan().StartsWith(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 })
                : bytes.AsSpan().StartsWith(new byte[] { 255, 216, 255 }), "image signature");
            image.Remove("uri");
            image["mimeType"] = mime;
            image["bufferView"] = views.Count;
            views.Add(new JsonObject { ["buffer"] = 0, ["byteOffset"] = Append(bytes), ["byteLength"] = bytes.Length });
        }
        if (!repack) return model;
        if (views.Count > 0) root["bufferViews"] = views;
        var merged = buffers[0]!.AsObject();
        merged.Remove("uri");
        merged["byteLength"] = output.Length;
        while (buffers.Count > 1) buffers.RemoveAt(buffers.Count - 1);
        var json = JsonSerializer.SerializeToUtf8Bytes(root);
        int jsonLength = Align(json.Length), binaryLength = Align((int)output.Length);
        int size = 28 + jsonLength + binaryLength;
        Check(size <= Limit, "packed model exceeds 128 MiB");
        var packed = new byte[size];
        model.AsSpan(0, 20).CopyTo(packed);
        BinaryPrimitives.WriteInt32LittleEndian(packed.AsSpan(8), size);
        BinaryPrimitives.WriteInt32LittleEndian(packed.AsSpan(12), jsonLength);
        json.CopyTo(packed, 20);
        packed.AsSpan(20 + json.Length, jsonLength - json.Length).Fill(0x20);
        BinaryPrimitives.WriteInt32LittleEndian(packed.AsSpan(20 + jsonLength), binaryLength);
        "BIN\0"u8.CopyTo(packed.AsSpan(24 + jsonLength));
        output.GetBuffer().AsSpan(0, (int)output.Length).CopyTo(packed.AsSpan(28 + jsonLength));
        return packed;
    }
}
