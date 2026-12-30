using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

internal static class SafeHouseGadgetModels
{
    internal const string ProjectFolder = "assets/models/gadgets/";
    internal const int MaximumBytes = 32 * 1024 * 1024;
    internal const string Version = "sly3-gadget-attachment:1";
    internal const string VersionArgument = "--gadget-attachment-version";

    internal sealed record Attachment(
        [property: JsonRequired] string File,
        [property: JsonRequired] int Joint,
        [property: JsonRequired] double[] Offset,
        [property: JsonRequired] double[] Rotation,
        [property: JsonRequired] double Scale);

    internal static string FileName(string id) => $"{id}.glb";
    internal static string ProjectPath(string id) => ProjectFolder + FileName(id);
    internal static Attachment Default(string id) => new(FileName(id), 61, [0.43, -0.23, 0], [0, -90, 90], 0.57);

    internal static void Validate(Attachment value, string? id = null)
    {
        if (string.IsNullOrEmpty(value.File) || !value.File.EndsWith(".glb", StringComparison.Ordinal)
            || (id is not null && value.File != FileName(id)) || Path.GetFileName(value.File) != value.File)
            throw new InvalidDataException("Choose a GLB in the Jetpack attachment editor.");
        if (value.Joint is < 0 or > 255) throw new InvalidDataException("A Sly attachment needs a transform slot from 0 to 255.");
        if (!ValidVector(value.Offset, 3) || !ValidVector(value.Rotation, 360)
            || !double.IsFinite(value.Scale) || value.Scale is < 0.05 or > 4)
            throw new InvalidDataException("Use an offset of ±3 m, a rotation of ±360°, and a scale from 0.05 to 4.");

        static bool ValidVector(double[]? values, double limit) =>
            values is { Length: 3 } && values.All(number => double.IsFinite(number) && Math.Abs(number) <= limit);
    }

    internal static byte[] Import(string path)
    {
        using var source = File.OpenRead(path);
        if (source.Length is < 20 or > MaximumBytes) throw new InvalidDataException("Use a static GLB up to 32 MiB.");
        var bytes = new byte[source.Length];
        source.ReadExactly(bytes);
        ValidateGlb(bytes);
        return bytes;
    }

    internal static void ValidateGlb(byte[] bytes)
    {
        if (bytes.Length is < 20 or > MaximumBytes || !bytes.AsSpan(0, 4).SequenceEqual("glTF"u8)
            || BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(4, 4)) != 2
            || BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8, 4)) != bytes.Length)
            throw new InvalidDataException("The attachment must be a self-contained glTF 2.0 binary GLB.");
        int jsonLength = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(12, 4));
        if (jsonLength <= 0 || jsonLength > bytes.Length - 20 || !bytes.AsSpan(16, 4).SequenceEqual("JSON"u8))
            throw new InvalidDataException("The attachment's GLB metadata is invalid.");
        using var document = JsonDocument.Parse(bytes.AsMemory(20, jsonLength));
        var root = document.RootElement;
        if (HasEntries("skins") || HasEntries("animations"))
            throw new InvalidDataException("Use a static attachment. It follows the character’s selected joint.");
        if (HasEntries("materials") && root.GetProperty("materials").EnumerateArray().Any(material =>
                material.TryGetProperty("alphaMode", out var alpha) && alpha.GetString() != "OPAQUE"))
            throw new InvalidDataException("The attachment only supports opaque GLB materials.");
        if (!root.TryGetProperty("meshes", out var meshes) || meshes.GetArrayLength() == 0
            || meshes.EnumerateArray().SelectMany(mesh => mesh.GetProperty("primitives").EnumerateArray()).Any(part =>
                part.TryGetProperty("targets", out _) || (part.TryGetProperty("mode", out var mode) && mode.GetInt32() != 4)))
            throw new InvalidDataException("The attachment needs triangle meshes without morph targets.");
        if (HasEntries("buffers") && root.GetProperty("buffers").EnumerateArray().Any(buffer => buffer.TryGetProperty("uri", out _))
            || HasEntries("images") && root.GetProperty("images").EnumerateArray().Any(image => !image.TryGetProperty("bufferView", out _)))
            throw new InvalidDataException("Embed the attachment's images and geometry in the GLB.");

        bool HasEntries(string key) => root.TryGetProperty(key, out var value) && value.GetArrayLength() > 0;
    }
}
