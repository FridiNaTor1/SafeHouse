using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Only saved, region-specific object parts can accompany a guest. Templates, thumbnails
// and editor metadata stay in the .slyn. The game checks the hashes against its installation.
internal static class GuestLevelParts
{
    internal const string Permission = "level.patch";
    internal const int MaxCount = 16;
    internal const int MaxBytes = 8 * 1024 * 1024;
    internal const int MaxTotalBytes = 12 * 1024 * 1024;
    private const string Root = "editor/native-worlds/";
    internal sealed record Part(int Record, string Index, string Fnv64, string Path, int Format);

    internal static bool IsObjectFile(string name) => name.StartsWith("files/Worlds/", StringComparison.Ordinal)
        && name.EndsWith("/Objects.bin", StringComparison.Ordinal);

    internal static void CheckObjects(string name, byte[] bytes)
    {
        if (bytes.Length is < 2 or > MaxBytes)
            throw new InvalidDataException($"Level part must be 2 bytes to 8 MiB: {name}");
        int count = BinaryPrimitives.ReadInt16LittleEndian(bytes);
        if (count < 0 || count > (bytes.Length - 2) / 13)
            throw new InvalidDataException($"Invalid Objects.bin record count: {name}");
    }

    private static string Text(JsonObject obj, string name) =>
        obj[name]?.GetValue<string>() ?? throw new InvalidDataException($"Missing level field '{name}'.");

    // Validate the same contract for locally built, imported and installed packages.
    internal static Part[] Parse(JsonObject doc, string[] regions)
    {
        if (!doc.TryGetPropertyValue("levelParts", out var value)) return [];
        if (regions.Length != 1 || value is not JsonArray { Count: >= 1 and <= MaxCount } array)
            throw new InvalidDataException("Level edits require one region and 1 to 16 object parts.");
        var result = new List<Part>(array.Count);
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var node in array)
        {
            if (node is not JsonObject { Count: 5 } entry || entry["record"]?.GetValue<int>() is not (>= 1 and <= 999)
                || entry["format"]?.GetValue<int>() != 3)
                throw new InvalidDataException("Expected a level record from 1 to 999 and extraction format 3.");
            var part = new Part(entry["record"]!.GetValue<int>(), Text(entry, "index"), Text(entry, "fnv64"), Text(entry, "path"), 3);
            if (part.Path.Length > 240 || !Regex.IsMatch(part.Path, @"\AWorlds/[A-Za-z0-9_]+/World/[0-9]{3} [A-Za-z0-9_-]+/Objects\.bin\z"))
                throw new InvalidDataException($"Unsupported level file '{part.Path}'. Only original group Objects.bin files are supported.");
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
        return result.ToArray();
    }

    // Read only the project snapshot. Never consult a filename supplied by a level manifest.
    internal static SortedDictionary<string, byte[]> Collect(ProjectArchive project, JsonObject package)
    {
        var files = new SortedDictionary<string, byte[]>(StringComparer.Ordinal);
        var parts = new List<Part>();
        string? region = null;
        int total = 0;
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
                if (!IsObjectFile(relative) || !files.TryAdd(relative, bytes))
                    throw new InvalidDataException($"Unexpected or duplicate level file: {name}");
                CheckObjects(relative, bytes);
                if (files.Count > MaxCount || (total += bytes.Length) > MaxTotalBytes)
                    throw new InvalidDataException("A C++ mod supports at most 16 level parts and 12 MiB of level data.");
                parts.Add(new(record, Text(source, "path"), Text(source, "fnv64").ToLowerInvariant(), relative["files/".Length..], 3));
            }
        }
        if (region != null)
        {
            if (!GuestLibrary.ReadRegions(project.Manifest).Contains(region))
                throw new InvalidDataException("The saved level belongs to a different edition than the C++ project.");
            package["regions"] = new JsonArray(region);
            package["levelParts"] = JsonSerializer.SerializeToNode(parts.OrderBy(p => p.Path, StringComparer.Ordinal), JsonSerializerOptions.Web);
            package["permissions"]!.AsArray().Add(Permission);
        }
        return files;
    }
}
