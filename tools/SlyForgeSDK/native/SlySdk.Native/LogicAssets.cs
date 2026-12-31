using System.Buffers.Binary;
using System.IO;
using System.Runtime.CompilerServices;
using System.Text.Json;

namespace SlySdk.Native;

internal static class LogicAssets
{
    private sealed record Counts(string Hash, int Parts, int Vertices, int Triangles);
    private static readonly ConditionalWeakTable<byte[], Counts> Checked = new();

    internal static void Check(LogicDocument document, bool nl)
    {
        var counts = new Dictionary<string, Counts>(StringComparer.Ordinal);
        long total = 0;
        foreach (var (path, data) in document.Assets)
        {
            if (!LogicDocument.ValidAsset(path) || data == null || data.Length is < 32 or > 1048576 ||
                (total += data.Length) > GuestLibrary.MaxPrivateBytes)
                throw new InvalidDataException(nl ? "Gebruik eigen GLB-bestanden tot 1 MiB per bestand en 8 MiB samen."
                    : "Use private GLBs up to 1 MiB each and 8 MiB in total.");
            try
            {
                var hash = GuestWorkspace.Hash(data);
                if (!Checked.TryGetValue(data, out var result) || result.Hash != hash)
                {
                    GuestLibrary.CheckAsset(path, data);
                    result = Inspect(data, hash);
                    Checked.AddOrUpdate(data, result);
                }
                counts.Add(path, result);
            }
            catch (Exception issue) when (issue is InvalidDataException or IOException or ArgumentException or
                InvalidOperationException or JsonException or KeyNotFoundException or FormatException or OverflowException or
                IndexOutOfRangeException or NotSupportedException or System.Runtime.InteropServices.COMException)
            {
                throw new InvalidDataException(Path.GetFileName(path) + " · " +
                    (nl ? "Gebruik een statisch GLB 2.0-model met ingesloten gegevens en driehoeken."
                        : "Choose a static GLB 2.0 model with embedded data and triangles."), issue);
            }
        }
        // The game counts repeated instances separately for the scene budget.
        int parts = 0, vertices = 0, triangles = 0;
        foreach (var o in document.Objects)
            if (counts.TryGetValue(o.Asset, out var item))
            {
                parts += item.Parts;
                vertices += item.Vertices;
                triangles += item.Triangles;
            }
        if (parts > 1024 || vertices > 262144 || triangles > 131072)
            throw new InvalidDataException(nl ? "De scène is te groot. Gebruik minder of eenvoudigere modellen."
                : "This scene is too large. Use fewer or simpler models.");
    }

    // Mirror the limits of guest asset_api_impl.h before loading geometry.
    // No filesystem or external URI resolver is provided to the model reader.
    private static Counts Inspect(byte[] data, string hash)
    {
        static void Require(bool ok)
        {
            if (!ok) throw new InvalidDataException("Unsupported guest GLB.");
        }
        int Length(int offset) => BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(offset, 4));
        int json = Length(12);
        Require(json is > 0 and <= 262144 && (json & 3) == 0 && (data.Length & 3) == 0 &&
            json <= data.Length - 32 && data.AsSpan(16, 4).SequenceEqual("JSON"u8));
        int binary = Length(20 + json);
        Require(binary == data.Length - json - 28 && data.AsSpan(24 + json, 4).SequenceEqual("BIN\0"u8));
        _ = GuestLibrary.Object(data.AsSpan(20, json).ToArray(), 32);
        using var tree = JsonDocument.Parse(data.AsMemory(20, json));
        var root = tree.RootElement;
        var buffers = root.GetProperty("buffers");
        var nodes = root.GetProperty("nodes");
        var meshes = root.GetProperty("meshes");
        var accessors = root.GetProperty("accessors");
        Require(root.GetProperty("asset").GetProperty("version").GetString() == "2.0" &&
            buffers.GetArrayLength() == 1 && !buffers[0].TryGetProperty("uri", out _) &&
            binary - (long)buffers[0].GetProperty("byteLength").GetInt32() is >= 0 and <= 3 &&
            nodes.GetArrayLength() <= 512 && meshes.GetArrayLength() <= 256 && accessors.GetArrayLength() <= 2048);
        if (root.TryGetProperty("extensionsRequired", out var extensions)) Require(extensions.GetArrayLength() == 0);
        if (root.TryGetProperty("materials", out var materials)) Require(materials.GetArrayLength() <= 256);
        if (root.TryGetProperty("images", out var images))
            foreach (var image in images.EnumerateArray())
            {
                bool uri = image.TryGetProperty("uri", out var imageData);
                Require(uri != image.TryGetProperty("bufferView", out _) &&
                    (!uri || imageData.GetString()?.StartsWith("data:image/", StringComparison.Ordinal) == true));
            }
        foreach (var accessor in accessors.EnumerateArray())
            Require(!accessor.TryGetProperty("sparse", out _) && accessor.TryGetProperty("bufferView", out _) &&
                accessor.GetProperty("count").GetInt32() is > 0 and <= 98304);
        int parts = 0, vertices = 0;
        foreach (var node in nodes.EnumerateArray())
        {
            if (!node.TryGetProperty("mesh", out var mesh)) continue;
            foreach (var primitive in meshes[mesh.GetInt32()].GetProperty("primitives").EnumerateArray())
            {
                var position = accessors[primitive.GetProperty("attributes").GetProperty("POSITION").GetInt32()];
                Require(++parts <= 256 && position.GetProperty("componentType").GetInt32() == 5126 &&
                    position.GetProperty("type").GetString() == "VEC3" &&
                    (vertices += position.GetProperty("count").GetInt32()) <= 65536);
            }
        }
        int triangles = SafeHouseWorldMeshes.ValidateModel(data);
        return new(hash, parts, vertices, triangles);
    }
}
