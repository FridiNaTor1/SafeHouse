using System.Buffers;
using System.Buffers.Binary;
using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

internal static class SafeHouseCharacterIndex
{
    internal sealed record Actor(string Group, string World, int WorldRecord, int GroupIndex, int Oid, int ClassId,
        string ClassName, string Part)
    {
        internal int[] Outfits { get; init; } = [];
        internal int? OutfitId { get; init; }
        internal string SourceIdentity => $"{World}:{GroupIndex}:{Oid}";
        internal string Identity => OutfitId is int outfit ? $"{SourceIdentity}:outfit:{outfit}" : SourceIdentity;
    }

    internal static Actor[] Read(SafeHouseInstallations.Installation game)
    {
        var actors = new List<Actor>();
        foreach (var world in game.Worlds)
        {
            if (world.Code.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || world.Code is "." or "..") continue;
            var directory = Path.Combine(game.DataDirectory, "Worlds", world.Code);
            var index = Path.Combine(directory, world.Code + ".world.json");
            if (!File.Exists(index)) continue;
            using var stream = File.OpenRead(index);
            using var document = JsonDocument.Parse(stream);
            var root = document.RootElement;
            var groups = root.GetProperty("groups").EnumerateArray().ToDictionary(
                item => item.GetProperty("index").GetInt32(), item => item.GetProperty("name").GetString() ?? "");
            foreach (var part in root.GetProperty("parts").EnumerateArray())
            {
                if (!part.TryGetProperty("objects", out var objects) || !part.TryGetProperty("file", out var file)
                    || file.GetString() is not { Length: > 0 } relative || Path.IsPathRooted(relative)) continue;
                var group = part.GetProperty("group").GetInt32();
                if (!groups.TryGetValue(group, out var groupName)) continue;
                var resolved = Path.GetFullPath(Path.Combine(directory, relative));
                if (Path.GetRelativePath(directory, resolved).StartsWith("..", StringComparison.Ordinal) ||
                    !MayContainActor(objects) || !File.Exists(resolved)) continue;
                foreach (var entry in objects.EnumerateArray())
                {
                    var type = entry.GetProperty("cid").GetInt32();
                    var oid = entry.GetProperty("oid").GetInt32();
                    if (!IsActor(type,oid)) continue;
                    var name = groupName.StartsWith("FK$X", StringComparison.Ordinal) ? groupName[4..] : groupName;
                    var kind = entry.TryGetProperty("class", out var label) ? label.GetString() ?? "" : "";
                    actors.Add(new Actor(name, world.Code, world.Record, group, oid, type, kind,
                        Path.GetRelativePath(game.DataDirectory, resolved))
                    {
                        Outfits = ReadOutfits(resolved, entry)
                    });
                }
            }
        }
        return actors.ToArray();
    }

    private static bool IsActor(int type, int oid) => type is >= 0x33 and <= 0x43 && oid > 0;

    // Avoid a filesystem lookup for thousands of parts known to contain only scenery.
    // Malformed metadata must follow the original missing-file and validation paths.
    internal static bool MayContainActor(JsonElement objects)
    {
        if (objects.ValueKind != JsonValueKind.Array) return true;
        foreach (var entry in objects.EnumerateArray())
        {
            if (entry.ValueKind != JsonValueKind.Object ||
                !entry.TryGetProperty("cid", out var cid) || cid.ValueKind != JsonValueKind.Number || !cid.TryGetInt32(out var type) ||
                !entry.TryGetProperty("oid", out var id) || id.ValueKind != JsonValueKind.Number || !id.TryGetInt32(out var oid) ||
                IsActor(type,oid)) return true;
        }
        return false;
    }

    // Embedded OUTFIT objects use the game's INITOUTFIT3 option stream. A byte
    // pattern alone is ambiguous in geometry and animation data, so accept only
    // complete records with known widths, typed outfit IDs and an exact end tag.
    private static int[] ReadOutfits(string file, JsonElement entry)
    {
        if (!entry.TryGetProperty("offset", out var start) || start.ValueKind != JsonValueKind.Number
            || !start.TryGetInt64(out var offset) || offset < 0
            || !entry.TryGetProperty("size", out var length) || length.ValueKind != JsonValueKind.Number
            || !length.TryGetInt32(out var size) || size is < 12 or > 8 * 1024 * 1024) return [];

        var buffer = ArrayPool<byte>.Shared.Rent(size);
        try
        {
            using var stream = File.OpenRead(file);
            if (offset > stream.Length - size) return [];
            stream.Position = offset;
            stream.ReadExactly(buffer, 0, size);
            ReadOnlySpan<byte> data = buffer.AsSpan(0, size);
            ReadOnlySpan<byte> header = [0x96, 0];
            while (data.Length >= 12)
            {
                var index = data.IndexOf(header);
                if (index < 0 || data.Length - index < 12) break;
                var candidate = data[index..];
                data = candidate[2..];
                if (BinaryPrimitives.ReadUInt16LittleEndian(candidate[6..]) != ushort.MaxValue) continue;
                var bytes = BinaryPrimitives.ReadInt32LittleEndian(candidate[8..]);
                if (bytes < 10 || bytes > candidate.Length - 12) continue;
                var ids = ParseOutfitOptions(candidate.Slice(12, bytes));
                if (ids.Length > 0) return ids;
            }
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException)
        {
            // An inaccessible optional part must not hide the rest of the library.
        }
        finally { ArrayPool<byte>.Shared.Return(buffer); }
        return [];
    }

    private static int[] ParseOutfitOptions(ReadOnlySpan<byte> data)
    {
        var ids = new List<int>();
        while (data.Length >= 2)
        {
            var code = BinaryPrimitives.ReadUInt16LittleEndian(data);
            data = data[2..];
            if (code == ushort.MaxValue) return data.IsEmpty ? ids.Distinct().ToArray() : [];
            var width = code switch
            {
                524 or 525 => 4,
                526 or 528 or 530 => 6,
                527 or 529 or 531 => 12,
                _ => 0
            };
            if (width == 0 || data.Length < width) return [];
            if (code == 526)
            {
                if (BinaryPrimitives.ReadUInt16LittleEndian(data) != 6 || ids.Count >= 32) return [];
                var id = BinaryPrimitives.ReadInt32LittleEndian(data[2..]);
                if (id <= 0) return [];
                ids.Add(id);
            }
            data = data[width..];
        }
        return [];
    }
}
