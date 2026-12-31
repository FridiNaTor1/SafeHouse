using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Only saved, region-specific object edits and their paired proxy capacities can accompany a guest. Templates, thumbnails
// and editor metadata stay in the .slyn. The game checks the hashes against its installation.
internal static class GuestLevelParts
{
    internal const string Permission = "level.patch";
    internal const int MaxCount = 16;
    // A transform change replaces the entire extracted object group. Keep
    // the same bounds as Studio and runtime/level_parts.h for one edition.
    private const int MaxBytes = 64 * 1024 * 1024;
    private const int TableBytes = 256 * 1024;
    internal const int MaxTotalBytes = 256 * 1024 * 1024;
    private const string Root = "editor/native-worlds/";
    internal sealed record Part(int Record, string Index, string Fnv64, string Path, int Format);

    internal static bool IsObjectFile(string name) => name.StartsWith("files/Worlds/", StringComparison.Ordinal)
        && name.EndsWith("/Objects.bin", StringComparison.Ordinal);

    private static bool IsTable(string name) =>
        Regex.IsMatch(name, @"\Afiles/Worlds/[A-Za-z0-9_]+/World/Groups\.bin\z");

    internal static bool IsLevelFile(string name) => IsObjectFile(name) || IsTable(name);

    internal static int FileLimit(string name) => IsTable(name) ? TableBytes : MaxBytes;

    // Check the uncompressed length before allocating a ZIP entry or installed
    // file. The same check applies to in-memory editor snapshots.
    internal static void CheckSize(string name, long length, int remaining)
    {
        if (length < 2)
            throw new InvalidDataException($"Truncated level part ({length} {(length == 1 ? "byte" : "bytes")}, minimum 2 bytes): {name}");
        if (length > FileLimit(name))
            throw new InvalidDataException(IsTable(name)
                ? $"Group table exceeds {TableBytes / 1024} KiB ({length} bytes): {name}"
                : $"Object file exceeds {MaxBytes / (1024 * 1024)} MiB ({length} bytes): {name}");
        if (length > remaining)
            throw new InvalidDataException($"Level data exceeds {MaxTotalBytes / (1024 * 1024)} MiB " +
                $"({MaxTotalBytes - remaining + length} bytes with this {length}-byte file): {name}");
    }

    private static int I16(byte[] data, int index) => BinaryPrimitives.ReadInt16LittleEndian(data.AsSpan(index));
    private static int I32(byte[] data, int index) => BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(index));
    private static void Require(bool ok, string error)
    {
        if (!ok) throw new InvalidDataException(error);
    }

    // Only the game has an authoritative extraction. Before packaging/review, reject
    // malformed local records and require the final record to be a placement proxy.
    private static void CheckPlacement(byte[] groups, byte[] objects)
    {
        const string invalid = "The saved group table must accompany a valid, newly placed shared object.";
        int table = 0;
        for (int prefix = 0; prefix < 2; ++prefix)
        {
            Require(table < groups.Length, invalid);
            int items = groups[table++];
            for (int i = 0; i < items; ++i)
            {
                Require(table <= groups.Length - 6, invalid);
                table += 6 + 4 * groups[table + 5];
            }
        }
        Require(table <= groups.Length - 2, invalid);
        int rows = I16(groups, table);
        table += 2;
        Require(rows > 0 && groups.Length == table + rows * 88, invalid);
        int count = I16(objects, 0), offset = 2, record = 0;
        var ids = new HashSet<int>();
        for (int i = 0; i < count; ++i)
        {
            record = offset;
            Require(offset <= objects.Length - 13, invalid);
            if (objects[offset] == 1)
                offset += 2 + 2 * objects[offset + 1] + 4 * objects[offset + 2];
            Require(offset <= objects.Length - 13, invalid);
            int size = I32(objects, offset + 9);
            Require(size >= 0 && size <= objects.Length - offset - 13, invalid);
            if (i < count - 1) ids.Add(I32(objects, offset + 3));
            offset += 13 + size;
        }
        Require(count > 0 && objects.Length - offset < 16 && offset - record == 79 &&
            objects[record] == 0 && I16(objects, record + 1) == 8 && I32(objects, record + 3) > 0 &&
            !ids.Contains(I32(objects, record + 3)) && I16(objects, record + 7) == -1 &&
            I32(objects, record + 9) == 66 && objects[record + 17] == 0 && I16(objects, record + 18) == -1 &&
            I32(objects, record + 68) == 255 && objects[record + 72] == 0 &&
            I32(objects, record + 73) == 2 && I16(objects, record + 77) == 0, invalid);
        for (int i = 0; i < 12; ++i)
            Require(float.IsFinite(BinaryPrimitives.ReadSingleLittleEndian(objects.AsSpan(record + 20 + i * 4))), invalid);
        int id = I32(objects, record + 13), matches = 0;
        for (int row = table; row < groups.Length; row += 88)
        {
            if (I32(groups, row + 72) != id) continue;
            Require(id > 0 && I32(groups, row + 64) == 0 && I32(groups, row + 80) > 1, invalid);
            ++matches;
        }
        Require(matches == 1, invalid);
    }

    internal static void CheckPayload(IEnumerable<Part> parts, IReadOnlyDictionary<string, byte[]> files)
    {
        int remaining = MaxTotalBytes;
        foreach (var world in parts.GroupBy(part => part.Index))
        {
            var table = world.SingleOrDefault(p => IsTable("files/" + p.Path));
            if (table != null)
                Require(world.Count() == 2, "A shared placement requires exactly one Objects.bin and one Groups.bin per edited level.");
            foreach (var part in world)
            {
                string name = "files/" + part.Path;
                var bytes = files[name];
                CheckSize(name, bytes.Length, remaining);
                remaining -= bytes.Length;
                if (part != table)
                    Require(I16(bytes, 0) >= 0 && I16(bytes, 0) <= (bytes.Length - 2) / 13, $"Invalid Objects.bin count: {part.Path}");
            }
            if (table != null)
                CheckPlacement(files["files/" + table.Path], files["files/" + world.Single(p => p != table).Path]);
        }
    }

    private static string Text(JsonObject obj, string name) =>
        obj[name]?.GetValue<string>() ?? throw new InvalidDataException($"Missing level field '{name}'.");

    // Validate the same contract for locally built, imported and installed packages.
    internal static Part[] Parse(JsonObject doc, string[] regions)
    {
        if (!doc.TryGetPropertyValue("levelParts", out var value)) return [];
        if (regions.Length != 1)
            throw new InvalidDataException("This reviewer supports level edits for one region. Use the current Studio for a combined PAL and USA package.");
        if (value is not JsonArray array)
            throw new InvalidDataException("Expected a levelParts array for the selected region.");
        if (array.Count is < 1 or > MaxCount)
            throw new InvalidDataException($"Expected 1 to {MaxCount} level parts, found {array.Count}.");
        var result = new List<Part>(array.Count);
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var node in array)
        {
            if (node is not JsonObject { Count: 5 } entry || entry["record"]?.GetValue<int>() is not (>= 1 and <= 999)
                || entry["format"]?.GetValue<int>() != 3)
                throw new InvalidDataException("Expected a level record from 1 to 999 and extraction format 3.");
            var part = new Part(entry["record"]!.GetValue<int>(), Text(entry, "index"), Text(entry, "fnv64"), Text(entry, "path"), 3);
            if (part.Path.Length > 240 || !IsTable("files/" + part.Path) &&
                !Regex.IsMatch(part.Path, @"\AWorlds/[A-Za-z0-9_]+/World/[0-9]{3} [A-Za-z0-9_-]+/Objects\.bin\z"))
                throw new InvalidDataException($"Unsupported level file '{part.Path}'.");
            var code = ProjectArchive.ValidatePath(part.Path)[1];
            if (part.Index != $"Worlds/{code}/{code}.world.json" || !Regex.IsMatch(part.Fnv64, @"\A[0-9a-f]{16}\z"))
                throw new InvalidDataException("Level index path or source hash does not match the level part.");
            if (!paths.Add(part.Path) || result.Count != 0 && string.CompareOrdinal(result[^1].Path, part.Path) >= 0)
                throw new InvalidDataException("Level parts must have unique paths in ordinal order.");
            foreach (var other in result)
                if ((other.Record == part.Record || other.Index.Equals(part.Index, StringComparison.OrdinalIgnoreCase))
                    && (other.Record != part.Record || other.Index != part.Index || other.Fnv64 != part.Fnv64))
                    throw new InvalidDataException("Conflicting level records, source indexes or hashes.");
            result.Add(part);
        }
        foreach (var table in result.Where(p => IsTable("files/" + p.Path)))
            Require(result.Count(p => p.Index == table.Index) == 2,
                "A group capacity change requires its matching level Objects.bin file.");
        return result.ToArray();
    }

    // Read only the project snapshot. Never consult a filename supplied by a level manifest.
    internal static SortedDictionary<string, byte[]> Collect(ProjectArchive project, JsonObject package)
    {
        var files = new SortedDictionary<string, byte[]>(StringComparer.Ordinal);
        var parts = new List<Part>();
        string? region = null;
        int remaining = MaxTotalBytes;
        if (project.Entries.Any(item => item.Key.StartsWith("files/Worlds/", StringComparison.OrdinalIgnoreCase)
            || item.Key.Equals("data/NativeWorldEdits.json", StringComparison.OrdinalIgnoreCase)
                && item.Value.Length != 0 && JsonNode.Parse(item.Value) is not JsonArray { Count: 0 }))
            throw new InvalidDataException("Save C++ level changes in the 3D editor. Loose level files and queued moves cannot be packaged.");
        var worlds = project.Entries.Where(item => item.Key.StartsWith(Root, StringComparison.OrdinalIgnoreCase))
            .GroupBy(item =>
            {
                var path = item.Key.Split('/', 5);
                if (path.Length != 5 || !item.Key.StartsWith(Root, StringComparison.Ordinal)
                    || path[2] is not ("Europe" or "USA") || !Regex.IsMatch(path[3], @"\A[0-9]{3}\z") || path[3] == "000")
                    throw new InvalidDataException($"Invalid saved level path: {item.Key}");
                return (Region: path[2], Record: int.Parse(path[3], System.Globalization.CultureInfo.InvariantCulture));
            });
        foreach (var group in worlds)
        {
            var (edition, record) = group.Key;
            string folder = FormattableString.Invariant($"{Root}{edition}/{record:D3}/");
            string manifest = folder + "mod.json";
            if (!project.Entries.TryGetValue(manifest, out var raw) || raw.Length is 0 or > ProjectArchive.MaxManifestSize)
                throw new InvalidDataException($"Missing or oversized saved level manifest: {manifest}");
            var meta = GuestLibrary.Object(raw);
            if (Text(meta, "format") != "safehouse-mod" || meta["format_version"]?.GetValue<int>() != 1
                || Text(meta, "game") != "sly3" || meta["files_format"]?.GetValue<int>() != 3
                || meta["regions"] is not JsonArray { Count: 1 } supported || supported[0]?.GetValue<string>() != edition
                || meta["worlds"] is not JsonArray sources)
                throw new InvalidDataException($"Invalid saved level edition or format: {manifest}");
            var entries = group.Where(item => item.Key != manifest).ToArray();
            if (entries.Length == 0 && sources.Count == 0) continue;
            if (entries.Length == 0 || sources.Count != 1 || sources[0] is not JsonObject source
                || source["record"]?.GetValue<int>() != record)
                throw new InvalidDataException($"The saved level must contain its own source and objects: {manifest}");
            if (region != null && edition != region)
                throw new InvalidDataException("Use one supported game edition for all level edits in a C++ mod.");
            region = edition;
            foreach (var (name, bytes) in entries)
            {
                string relative = name[folder.Length..];
                if (!IsLevelFile(relative) || !files.TryAdd(relative, bytes))
                    throw new InvalidDataException($"Unexpected or duplicate level file: {name}");
                if (files.Count > MaxCount)
                    throw new InvalidDataException($"Expected at most {MaxCount} level parts, found {files.Count}.");
                CheckSize(relative, bytes.Length, remaining);
                remaining -= bytes.Length;
                parts.Add(new(record, Text(source, "path"), Text(source, "fnv64").ToLowerInvariant(), relative["files/".Length..], 3));
            }
        }
        if (region != null)
        {
            if (!GuestLibrary.ReadRegions(project.Manifest).Contains(region))
                throw new InvalidDataException("The saved level belongs to a different edition than the C++ project.");
            package["regions"] = new JsonArray(region);
            package["levelParts"] = JsonSerializer.SerializeToNode(parts.OrderBy(p => p.Path, StringComparer.Ordinal), JsonSerializerOptions.Web);
            CheckPayload(Parse(package, [region]), files);
            package["permissions"]!.AsArray().Add(Permission);
        }
        return files;
    }
}
