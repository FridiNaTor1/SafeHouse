using System.Buffers.Binary;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Media;

namespace SlySdk.Native;

internal static class GltfUvEdit
{
    private const int MaxCoordinates = 2_000_000;

    internal static byte[] Transform(byte[] document, int? material, Matrix transform, bool allMaterials = false)
    {
        if (transform.IsIdentity) return document;
        var root = GltfMaterialEdit.ReadDocument(document, out var jsonLength);
        var accessors = root["accessors"]!.AsArray();
        var views = root["bufferViews"]!.AsArray();
        var buffers = root["buffers"]!.AsArray();
        var bufferData = new Dictionary<int, ReadOnlyMemory<byte>>();
        var editedAccessors = new Dictionary<int, int>();
        using var output = new MemoryStream();
        using var writer = new BinaryWriter(output);
        var totalCoordinates = 0;
        foreach (var mesh in root["meshes"]!.AsArray().OfType<JsonObject>())
        foreach (var primitive in mesh["primitives"]!.AsArray().OfType<JsonObject>())
        {
            var mode = Number(primitive, "mode", 4);
            if (mode is < 4 or > 6) continue;
            var slot = primitive["material"]?.GetValue<int>();
            if (!allMaterials && slot != material) continue;
            var binding = slot.HasValue ? root["materials"]?[slot.Value]?["pbrMetallicRoughness"]?["baseColorTexture"] : null;
            var coordinate = "TEXCOORD_" + (binding?["texCoord"]?.GetValue<int>() ?? 0);
            if (primitive["attributes"] is not JsonObject attributes || attributes[coordinate] is not JsonNode source) continue;
            var id = source.GetValue<int>();
            if (!editedAccessors.TryGetValue(id, out var edited))
            {
                var accessor = accessors[id]!.AsObject();
                var view = views[Number(accessor, "bufferView")]!.AsObject();
                var start = Number(accessor, "byteOffset", 0);
                var viewStart = Number(view, "byteOffset", 0);
                var viewLength = Number(view, "byteLength");
                var type = Number(accessor, "componentType");
                var componentBytes = type switch { 5121 => 1, 5123 => 2, 5126 => 4, _ => 0 };
                var size = 2 * componentBytes;
                var count = Number(accessor, "count");
                var stride = Number(view, "byteStride", size);
                var buffer = ReadBuffer(Number(view, "buffer"));
                if (accessor["type"]?.GetValue<string>() != "VEC2" || accessor["sparse"] is not null || componentBytes == 0
                    || (type != 5126 && accessor["normalized"]?.GetValue<bool>() != true)
                    || count is <= 0 or > MaxCoordinates || totalCoordinates > MaxCoordinates - count || stride < size
                    || start < 0 || viewStart < 0 || viewLength < 0 || (long)viewStart + viewLength > buffer.Length
                    || (long)start + (long)stride * (count - 1) + size > viewLength)
                    throw new InvalidDataException("This UV accessor uses an unsupported format or exceeds its buffer.");
                totalCoordinates += count;
                var outputOffset = output.Position;
                for (int vertex = 0; vertex < count; vertex++)
                {
                    var input = buffer.Span.Slice(viewStart + start + stride * vertex, size);
                    var point = transform.Transform(new Point(ReadCoordinate(input, type), ReadCoordinate(input[componentBytes..], type)));
                    var u = (float)point.X;
                    var v = (float)point.Y;
                    if (!float.IsFinite(u) || !float.IsFinite(v)) throw new InvalidDataException("Edited texture coordinates must be finite.");
                    writer.Write(u);
                    writer.Write(v);
                }
                edited = accessors.Count;
                accessors.Add(new JsonObject { ["bufferView"] = views.Count, ["componentType"] = 5126, ["count"] = count, ["type"] = "VEC2" });
                views.Add(new JsonObject { ["buffer"] = buffers.Count, ["byteOffset"] = outputOffset, ["byteLength"] = output.Position - outputOffset,
                    ["target"] = 34962 });
                editedAccessors.Add(id, edited);
            }
            attributes[coordinate] = edited;
        }

        if (editedAccessors.Count == 0) throw new InvalidDataException("The selected material has no editable UV coordinates.");
        buffers.Add(new JsonObject { ["byteLength"] = output.Length,
            ["uri"] = "data:application/octet-stream;base64," + Convert.ToBase64String(output.GetBuffer(), 0, checked((int)output.Length)) });
        return GltfMaterialEdit.WriteDocument(document, jsonLength, root);

        ReadOnlyMemory<byte> ReadBuffer(int id)
        {
            if (bufferData.TryGetValue(id, out var saved)) return saved;
            var definition = buffers[id]!.AsObject();
            var length = Number(definition, "byteLength");
            if (length < 0 || length > 128 * 1024 * 1024) throw new InvalidDataException("The glTF buffer has an invalid size.");
            ReadOnlyMemory<byte> data;
            if (definition["uri"]?.GetValue<string>() is { } uri)
            {
                var separator = uri.IndexOf(',');
                if (!uri.StartsWith("data:", StringComparison.OrdinalIgnoreCase) || separator < 0
                    || !uri.AsSpan(0, separator).EndsWith(";base64", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("The UV buffer must be embedded in the project GLB.");
                data = Convert.FromBase64String(uri[(separator + 1)..]);
            }
            else
            {
                var chunk = 20 + jsonLength;
                if (id != 0 || chunk > document.Length - 8 || !document.AsSpan(chunk + 4, 4).SequenceEqual("BIN\0"u8))
                    throw new InvalidDataException("The project GLB is missing its binary buffer.");
                var size = BinaryPrimitives.ReadInt32LittleEndian(document.AsSpan(chunk, 4));
                if (size < 0 || size > document.Length - chunk - 8) throw new InvalidDataException("The GLB binary buffer is incomplete.");
                data = document.AsMemory(chunk + 8, size);
            }
            if (length > data.Length) throw new InvalidDataException("The glTF buffer is shorter than declared.");
            data = data[..length];
            bufferData.Add(id, data);
            return data;
        }
    }

    private static int Number(JsonObject item, string key, int fallback = -1) => item[key]?.GetValue<int>() ?? fallback;

    private static double ReadCoordinate(ReadOnlySpan<byte> bytes, int component) => component switch
    {
        5121 => bytes[0] / 255.0,
        5123 => BinaryPrimitives.ReadUInt16LittleEndian(bytes) / 65535.0,
        _ => BinaryPrimitives.ReadSingleLittleEndian(bytes)
    };
}
