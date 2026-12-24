using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

public static class SafeHouseTexturePack
{
    private const int MaxTextureSize = 128 * 1024 * 1024;
    private const long MaxArchiveSize = 512L * 1024 * 1024;
    private static readonly DateTimeOffset PackageDate = new(1980, 1, 1, 0, 0, 0, TimeSpan.Zero);
    private static readonly byte[] Signature = [137, 80, 78, 71, 13, 10, 26, 10];
    private static readonly Regex TextureName = new(@"\A([1-9][0-9]{0,9})x([1-9][0-9]{0,9})_[0-9a-f]{16}\.png\z",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex Id = new(@"\A[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,63}\z");
    private static readonly Regex DeviceName = new(@"\A(?:con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[1-9])(?:\.|\z)",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly JsonSerializerOptions ManifestJson = new() { WriteIndented = true };
    private static readonly uint[] CrcTable = Enumerable.Range(0, 256).Select(index =>
    {
        var value = (uint)index;
        for (var bit = 0; bit < 8; bit++)
            value = (value & 1) == 1 ? 0xedb88320u ^ (value >> 1) : value >> 1;
        return value;
    }).ToArray();

    public static bool IsTextureName(string? name)
    {
        if (name is null)
            return false;
        var match = TextureName.Match(name);
        return match.Success && int.TryParse(match.Groups[1].Value, out _) && int.TryParse(match.Groups[2].Value, out _);
    }

    public static void Save(string filename, JsonObject sourceManifest, IReadOnlyDictionary<string, byte[]> replacements,
        byte[]? cover = null)
    {
        ArgumentNullException.ThrowIfNull(sourceManifest);
        ArgumentNullException.ThrowIfNull(replacements);
        var maxReplacements = cover is null ? 8191 : 8190;
        if (replacements.Count == 0 || replacements.Count > maxReplacements)
            throw new InvalidDataException($"Een texturepakket moet tussen 1 en {maxReplacements:N0} vervangingen bevatten.");

        var manifest = CreateManifest(sourceManifest);
        SafeHouseModCover.SetManifest(manifest, cover);
        var metadata = Encoding.UTF8.GetBytes(manifest.ToJsonString(ManifestJson) + "\n");

        var files = new SortedDictionary<string, byte[]>(StringComparer.Ordinal);
        long size = metadata.Length + (cover?.LongLength ?? 0L);
        foreach (var (basename, bytes) in replacements)
        {
            if (!IsTextureName(basename))
                throw new InvalidDataException($"Ongeldige SafeHouse-textuurnaam '{basename}'. Kies een naam met het formaat <breedte>x<hoogte>_<hash>.png.");
            if (bytes is null)
                throw new InvalidDataException($"De PNG voor '{basename}' ontbreekt.");
            var canonical = basename.ToLowerInvariant();
            if (!files.TryAdd(canonical, bytes))
                throw new InvalidDataException($"Dubbele texturevervanging '{canonical}'.");
            size += bytes.LongLength;
            if (bytes.Length > MaxTextureSize || size > MaxArchiveSize)
                throw new InvalidDataException($"Texture '{canonical}' overschrijdt de pakketlimiet.");
            ValidatePng(bytes, canonical);
        }

        var destination = Path.GetFullPath(filename);
        var directory = Path.GetDirectoryName(destination)!;
        Directory.CreateDirectory(directory);
        var temporary = Path.Combine(directory, $".sly-textures-{Guid.NewGuid():N}.tmp");
        var ownsTemporary = false;
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                ownsTemporary = true;
                using (var archive = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: true))
                {
                    WriteEntry(archive, "mod.json", metadata, CompressionLevel.Fastest);
                    SafeHouseModCover.WriteEntry(archive, cover);
                    foreach (var (name, bytes) in files)
                        WriteEntry(archive, "files/Textures/" + name, bytes, CompressionLevel.NoCompression);
                }
                if (stream.Length > MaxArchiveSize)
                    throw new InvalidDataException("Het texturearchief overschrijdt 512 MiB.");
                stream.Flush(flushToDisk: true);
            }
            File.Move(temporary, destination, overwrite: true);
            ownsTemporary = false;
        }
        finally
        {
            if (ownsTemporary)
                File.Delete(temporary);
        }
    }

    private static string RequiredText(JsonObject manifest, string property, int limit, bool allowEmpty = false)
    {
        if (manifest[property] is not JsonValue json || !json.TryGetValue<string>(out var text) || text is null
            || text.Length > limit || (!allowEmpty && string.IsNullOrWhiteSpace(text)))
            throw new InvalidDataException($"Ongeldig projectmanifestveld '{property}'.");
        return text;
    }

    internal static JsonObject CreateManifest(JsonObject source)
    {
        var id = RequiredText(source, "id", 64);
        if (!Id.IsMatch(id) || id.EndsWith('.') || DeviceName.IsMatch(id))
            throw new InvalidDataException("Ongeldige SafeHouse-pakket-id.");
        var manifest = new JsonObject
        {
            ["format"] = "safehouse-mod",
            ["format_version"] = 1,
            ["game"] = "sly3",
            ["regions"] = source["regions"] is JsonArray { Count: > 0 } regions ? regions.DeepClone() : new JsonArray("Europe"),
            ["id"] = id,
            ["name"] = RequiredText(source, "name", 120),
            ["version"] = RequiredText(source, "version", 64),
            ["author"] = RequiredText(source, "author", 120),
            ["description"] = RequiredText(source, "description", 16000, allowEmpty: true)
        };
        if (source["category"] is JsonValue entry && entry.TryGetValue<string>(out var category)
            && !string.IsNullOrWhiteSpace(category) && category.Length <= 64)
            manifest["category"] = category;
        return manifest;
    }

    private static void WriteEntry(ZipArchive archive, string name, byte[] bytes, CompressionLevel compression)
    {
        var entry = archive.CreateEntry(name, compression);
        entry.LastWriteTime = PackageDate;
        using var output = entry.Open();
        output.Write(bytes);
    }

    private static void ValidatePng(ReadOnlySpan<byte> bytes, string name)
    {
        var invalid = $"Ongeldige PNG voor '{name}'.";
        if (!bytes.StartsWith(Signature))
            throw new InvalidDataException(invalid);

        var offset = Signature.Length;
        var indexed = false;
        var hasPalette = false;
        var dataStarted = false;
        var dataEnded = false;
        var hasImageData = false;
        while (bytes.Length - offset >= 12)
        {
            var chunkLength = BinaryPrimitives.ReadUInt32BigEndian(bytes[offset..]);
            if (chunkLength > bytes.Length - offset - 12)
                throw new InvalidDataException(invalid);
            var size = (int)chunkLength;
            var typeAndData = bytes.Slice(offset + 4, size + 4);
            var kind = typeAndData[..4];
            var content = typeAndData[4..];
            var expectedCrc = BinaryPrimitives.ReadUInt32BigEndian(bytes[(offset + 8 + size)..]);
            var crc = uint.MaxValue;
            foreach (var value in typeAndData)
                crc = CrcTable[(crc ^ value) & 255] ^ (crc >> 8);
            if (~crc != expectedCrc)
                throw new InvalidDataException($"Ongeldige PNG-CRC voor '{name}'.");

            var isHeader = kind.SequenceEqual("IHDR"u8);
            if ((offset == Signature.Length) != isHeader)
                throw new InvalidDataException(invalid);
            offset += size + 12;

            if (isHeader)
            {
                if (size != 13 || !ValidPngHeader(content))
                    throw new InvalidDataException(invalid);
                indexed = content[9] == 3;
            }
            else if (kind.SequenceEqual("PLTE"u8))
            {
                if (hasPalette || dataStarted || size == 0 || size > 768 || size % 3 != 0)
                    throw new InvalidDataException(invalid);
                hasPalette = true;
            }
            else if (kind.SequenceEqual("IDAT"u8))
            {
                if (dataEnded || (indexed && !hasPalette))
                    throw new InvalidDataException(invalid);
                dataStarted = true;
                hasImageData |= size != 0;
            }
            else if (kind.SequenceEqual("IEND"u8))
            {
                if (size == 0 && hasImageData && offset == bytes.Length)
                    return;
                throw new InvalidDataException(invalid);
            }
            else
            {
                if ((kind[0] & 32) == 0)
                    throw new InvalidDataException(invalid);
                dataEnded |= dataStarted;
            }
        }
        throw new InvalidDataException(invalid);
    }

    private static bool ValidPngHeader(ReadOnlySpan<byte> header)
    {
        var width = BinaryPrimitives.ReadUInt32BigEndian(header);
        var height = BinaryPrimitives.ReadUInt32BigEndian(header[4..]);
        var depth = header[8];
        var validDepth = header[9] switch
        {
            0 => depth is 1 or 2 or 4 or 8 or 16,
            2 or 4 or 6 => depth is 8 or 16,
            3 => depth is 1 or 2 or 4 or 8,
            _ => false
        };
        return width is > 0 and <= int.MaxValue && height is > 0 and <= int.MaxValue && validDepth
            && header[10] == 0 && header[11] == 0 && header[12] is 0 or 1;
    }
}
