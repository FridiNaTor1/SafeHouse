using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

// Native authoring assets stay outside Snapshot.Parts and all runtime packaging paths.
internal static partial class SafeHouseNativeWorldProject
{
    private const string PrefabRoot = "editor/native-prefabs/";
    private const string Definition = ".prefab.json";
    private const string Source = "source.json";
    private const int MaxDefinition = 16 * 1024 * 1024;
    private const int MaxThumbnail = 1024 * 1024;

    private static string PrefabFolder(Game game, World? world) => PrefabRoot + game.Region + "/" +
        (world == null ? "" : FormattableString.Invariant($"{world.Record:D3}/"));

    internal static bool HasAuthoringData(ProjectArchive? archive, Game game, World world)
        => Count(archive, game, world) != 0 || HasPrefabData(archive, game, world)
            || HasAtmosphere(archive, game, world);

    // A surviving thumbnail or source marker still needs validation when opening the world.
    // UI probes only inspect keys. Parsing, source reads and hashing belong to Restore/Capture.
    internal static bool HasPrefabData(ProjectArchive? archive, Game game, World? world = null)
    {
        var folder = PrefabFolder(game, world);
        return archive?.Entries.Keys.Any(path => path.StartsWith(folder, StringComparison.OrdinalIgnoreCase)) == true;
    }

    internal static int PrefabCount(ProjectArchive? archive, Game game, World? world = null)
    {
        var folder = PrefabFolder(game, world);
        return archive?.Entries.Keys.Count(path => path.StartsWith(folder, StringComparison.Ordinal)
            && path.EndsWith(Definition, StringComparison.Ordinal)) ?? 0;
    }

    // A project containing only templates has no worlds[] entry in the native mod.json.
    // Bind it to the same original index as a baked world before restoring its raw records.
    private static byte[] PrefabSource(Game game, Snapshot snapshot, Dictionary<string, byte[]>? definitions)
    {
        var hash = snapshot.WorldHash.Length == 0 ? OriginalHash(game, snapshot.IndexPath) : snapshot.WorldHash;
        // The first authoring schema had no inventory. Keep those archives readable and
        // add the inventory on the next save. Optional thumbnails are never required.
        if (definitions == null) return JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 1, game = "sly3", region = game.Region, format = snapshot.Format,
            record = snapshot.World.Record, path = snapshot.IndexPath, fnv64 = hash
        });
        return JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 2, game = "sly3", region = game.Region, format = snapshot.Format,
            record = snapshot.World.Record, path = snapshot.IndexPath, fnv64 = hash,
            files = definitions.Where(p => p.Key.EndsWith(Definition, StringComparison.Ordinal))
                .OrderBy(p => p.Key, StringComparer.Ordinal)
                .Select(p => new { name = p.Key, sha256 = Convert.ToHexString(SHA256.HashData(p.Value)) })
        });
    }

    private static Dictionary<string, byte[]> LoadPrefabs(ProjectArchive archive, Game game, World world, ref Snapshot? snapshot)
    {
        var folder = PrefabFolder(game, world);
        var files = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        foreach (var (path, bytes) in archive.Entries)
        {
            if (!path.StartsWith(folder, StringComparison.OrdinalIgnoreCase)) continue;
            if (!path.StartsWith(folder, StringComparison.Ordinal))
                throw new InvalidDataException($"Unexpected prefab folder spelling: '{path}'.");
            files.Add(path[folder.Length..], bytes);
        }
        if (files.Count == 0) return files;
        CheckRegion(archive, game);
        if (snapshot == null)
        {
            if (!files.Remove(Manifest, out var manifest))
                throw new InvalidDataException($"Missing prefab project manifest for {world.Code}.");
            snapshot = CheckSnapshot(game, world, manifest, new Dictionary<string, byte[]>());
        }
        if (!files.Remove(Source, out var metadata)) throw new InvalidDataException($"Missing prefab source for {world.Code}.");
        if (!files.Keys.Any(name => name.EndsWith(Definition, StringComparison.Ordinal)))
            throw new InvalidDataException($"Missing prefab definitions for {world.Code}.");
        CheckPrefabs(files, world);
        if (!metadata.AsSpan().SequenceEqual(PrefabSource(game, snapshot, files)) &&
            !metadata.AsSpan().SequenceEqual(PrefabSource(game, snapshot, null)))
            throw new InvalidDataException($"Prefab source or file list does not match {game.Region} {world.Code}. Check the world hash, files format and saved definitions.");
        return files;
    }

    private static void PreservePrefabs(Dictionary<string, byte[]> previous, Dictionary<string, byte[]> incoming)
    {
        // The native editor has no delete operation. A missing definition means an incomplete
        // checkpoint, even if the remaining world patch and all other definitions are valid.
        foreach (var (name, bytes) in previous)
        {
            if (!name.EndsWith(Definition, StringComparison.Ordinal)) continue;
            if (!incoming.TryGetValue(name, out var current))
                throw new InvalidDataException($"Incomplete Map Editor save: missing previously saved prefab '{name}'.");
            var png = name[..^Definition.Length] + ".png";
            if (previous.TryGetValue(png, out var thumbnail) && bytes.AsSpan().SequenceEqual(current))
                incoming.TryAdd(png, thumbnail);
        }
    }

    private static Dictionary<string, byte[]> ReadPrefabFiles(string directory, World world, long used)
    {
        var files = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        var root = Path.Combine(directory, "prefabs");
        if (!HasProjectDirectory(root)) return files;
        foreach (var path in Directory.EnumerateFileSystemEntries(root))
        {
            CheckLink(path);
            string name = Path.GetFileName(path);
            if (Directory.Exists(path) || files.Count >= ProjectArchive.MaxEntryCount - 1)
                throw new InvalidDataException($"Unexpected prefab directory or too many files at '{name}'.");
            var bytes = ReadFile(path, Math.Min(PrefabLimit(name), ProjectArchive.MaxArchiveSize - used));
            used += bytes.Length;
            files.Add(name, bytes);
        }
        CheckPrefabs(files, world);
        return files;
    }

    private static int PrefabLimit(string name)
    {
        if (ProjectArchive.ValidatePath(name).Length == 1)
        {
            if (name.EndsWith(Definition, StringComparison.Ordinal)) return MaxDefinition;
            if (name.EndsWith(".png", StringComparison.Ordinal)) return MaxThumbnail;
        }
        throw new InvalidDataException($"Unexpected prefab file '{name}'. Only flat .prefab.json and .png files are supported.");
    }

    private static void CheckPrefabs(Dictionary<string, byte[]> files, World world)
    {
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var (name, bytes) in files)
        {
            try
            {
                if (!names.Add(name) || bytes.Length == 0 || bytes.Length > PrefabLimit(name))
                    throw new InvalidDataException("Duplicate, empty or oversized file.");
                if (name.EndsWith(Definition, StringComparison.Ordinal))
                    CheckDefinition(name, bytes, world);
                else
                {
                    if (!files.ContainsKey(name[..^4] + Definition)) throw new InvalidDataException("Thumbnail has no matching prefab.");
                    CheckThumbnail(bytes);
                }
            }
            catch (Exception ex) when (ex is InvalidDataException or JsonException or FormatException or InvalidOperationException
                or KeyNotFoundException or ArgumentException)
            {
                throw new InvalidDataException($"Invalid prefab '{name}': {ex.Message}", ex);
            }
        }
    }

    private static void Fields(JsonElement item, params ReadOnlySpan<string> names)
    {
        if (item.ValueKind != JsonValueKind.Object || item.EnumerateObject().Count() != names.Length)
            throw new InvalidDataException("Unexpected, missing or duplicate prefab field.");
        foreach (string field in names)
            if (!item.TryGetProperty(field, out _)) throw new InvalidDataException($"Missing prefab field '{field}'.");
    }

    private static string Label(JsonElement item, string field, int limit)
    {
        var value = item.GetProperty(field).GetString();
        if (string.IsNullOrEmpty(value) || Encoding.UTF8.GetByteCount(value) > limit || value.Any(c => c < 32 || c == 127))
            throw new InvalidDataException($"Invalid '{field}' label.");
        return value;
    }

    private static void CheckDefinition(string file, byte[] bytes, World world)
    {
        using var json = JsonDocument.Parse(bytes, new JsonDocumentOptions { MaxDepth = 8 });
        var root = json.RootElement;
        Fields(root, "format", "version", "game", "from", "name", "center", "members");
        if (root.GetProperty("format").GetString() != "safehouse-prefab" || root.GetProperty("version").GetInt32() != 1
            || root.GetProperty("game").GetString() != "Sly 3" || Label(root, "from", 128) != world.Code)
            throw new InvalidDataException($"Expected a Sly 3 version 1 prefab from {world.Code}.");
        // Mirror the native filename conversion (SafeFileName operates on UTF-8 bytes).
        var label = Encoding.UTF8.GetBytes(Label(root, "name", 128));
        var stem = new string(label.Select(b => char.IsAsciiLetterOrDigit((char)b) || (char)b is ' ' or '-' or '_' ? (char)b : '_').ToArray()).TrimEnd(' ');
        if (stem.Length == 0) stem = "prefab";
        if (file != stem + Definition) throw new InvalidDataException("The filename does not match the prefab name.");
        var center = root.GetProperty("center");
        if (center.GetArrayLength() != 3 || center.EnumerateArray().Any(v => !float.IsFinite(v.GetSingle())))
            throw new InvalidDataException("Expected a finite XYZ center.");
        var members = root.GetProperty("members");
        if (members.GetArrayLength() is < 1 or > 2048) throw new InvalidDataException("Expected 1 to 2048 members.");
        var ids = new HashSet<int>();
        var links = new List<int>();
        foreach (var member in members.EnumerateArray()) CheckMember(member, ids, links);
        foreach (var target in links)
            if (!ids.Contains(target)) throw new InvalidDataException($"Unresolved member reference to OID {target}.");
    }

    private static void CheckMember(JsonElement member, HashSet<int> ids, List<int> links)
    {
        Fields(member, "name", "oid", "cid", "record", "matrix", "records", "refs", "scripts");
        Label(member, "name", 1024);
        var record = Convert.FromHexString(member.GetProperty("record").GetString() ?? "");
        if (record.Length < 16 || record[0] > 3) throw new InvalidDataException("Invalid Sly 3 record mode or length.");
        int Short(int offset) => BinaryPrimitives.ReadInt16LittleEndian(record.AsSpan(offset));
        int Int(int offset) => BinaryPrimitives.ReadInt32LittleEndian(record.AsSpan(offset));
        int header = record[0] == 1 ? 3 + record[1] * 2 + record[2] * 4 : 1;
        int body = header + 12, top = header + 2;
        if (body > record.Length || Short(header) < 0 || Short(header) != member.GetProperty("cid").GetInt32()
            || Int(top) != member.GetProperty("oid").GetInt32() || Int(top + 6) != record.Length - body)
            throw new InvalidDataException("Record CID, OID or body length does not match its header.");

        var occupied = new bool[record.Length];
        void Reserve(int at, int length)
        {
            if (at < body || at > record.Length - length || occupied.AsSpan(at, length).Contains(true))
                throw new InvalidDataException($"Overlapping or out-of-range record offset {at}.");
            occupied.AsSpan(at, length).Fill(true);
        }
        int matrix = member.GetProperty("matrix").GetInt32();
        Reserve(matrix, 48);
        for (int i = 0; i < 48; i += 4)
            if (!float.IsFinite(BinaryPrimitives.ReadSingleLittleEndian(record.AsSpan(matrix + i))))
                throw new InvalidDataException("The member matrix contains a non-finite value.");

        bool foundTop = false;
        var modules = new Dictionary<int, int>();
        foreach (var entry in member.GetProperty("records").EnumerateArray())
        {
            Fields(entry, "at", "oid");
            int at = entry.GetProperty("at").GetInt32(), oid = entry.GetProperty("oid").GetInt32();
            if (at == top) foundTop = true;
            else
            {
                if (at < body + 2) throw new InvalidDataException($"Invalid nested record offset {at}.");
                Reserve(at - 2, 12); // CID, OID, module and body length
                int length = Int(at + 6);
                if (length < 0 || length > record.Length - at - 10)
                    throw new InvalidDataException($"Invalid nested record length at offset {at}.");
            }
            if (oid <= 0 || Int(at) != oid || ids.Count >= 32767 || !ids.Add(oid))
                throw new InvalidDataException($"Invalid, duplicate or excessive record OID {oid}.");
            int script = Short(at + 4);
            if (script < -1) throw new InvalidDataException($"Invalid script module {script} at offset {at + 4}.");
            if (script >= 0) modules.Add(at + 4, script);
        }
        if (!foundTop) throw new InvalidDataException("The top-level OID is missing from records.");
        foreach (var link in member.GetProperty("refs").EnumerateArray())
        {
            Fields(link, "at", "oid");
            int at = link.GetProperty("at").GetInt32(), oid = link.GetProperty("oid").GetInt32();
            Reserve(at, 4);
            if (Int(at) != oid || links.Count >= 65536) throw new InvalidDataException($"Invalid or excessive OID references at {at}.");
            links.Add(oid);
        }
        // Preserve the original script bytes as data. Placement and script resolution belong to the native editor.
        foreach (var script in member.GetProperty("scripts").EnumerateArray())
        {
            Fields(script, "at", "module", "text");
            int at = script.GetProperty("at").GetInt32();
            if (!modules.Remove(at, out int number) || number != script.GetProperty("module").GetInt32()
                || script.GetProperty("text").GetString() is not { Length: > 0 } text || text.Contains('\0'))
                throw new InvalidDataException($"Duplicate, empty or mismatched script module at offset {at}.");
        }
        if (modules.Count > 0) throw new InvalidDataException("Missing script module for a record.");
    }

    // Native thumbnails use non-interlaced, 8-bit RGBA. Validate chunk boundaries, CRCs and the
    // bounded scanline stream without allocating an image from untrusted dimensions.
    private static void CheckThumbnail(ReadOnlySpan<byte> bytes)
    {
        static InvalidDataException Bad() => new("Expected an intact 128×128 RGBA PNG thumbnail.");
        if (!bytes.StartsWith(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 })) throw Bad();
        bytes = bytes[8..];
        using var pixels = new MemoryStream();
        bool header = false, end = false;
        while (bytes.Length >= 12 && !end)
        {
            int length = BinaryPrimitives.ReadInt32BigEndian(bytes);
            if (length < 0 || length > bytes.Length - 12) throw Bad();
            var type = bytes.Slice(4, 4);
            var chunk = bytes.Slice(8, length);
            uint crc = uint.MaxValue;
            foreach (byte value in bytes.Slice(4, length + 4))
            {
                crc ^= value;
                for (int bit = 0; bit < 8; bit++) crc = (crc & 1) != 0 ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
            }
            if (~crc != BinaryPrimitives.ReadUInt32BigEndian(bytes[(8 + length)..])) throw Bad();
            if (!header)
            {
                if (!type.SequenceEqual("IHDR"u8) || !chunk.SequenceEqual(new byte[] { 0, 0, 0, 128, 0, 0, 0, 128, 8, 6, 0, 0, 0 })) throw Bad();
                header = true;
            }
            else if (type.SequenceEqual("IDAT"u8)) pixels.Write(chunk);
            else if (type.SequenceEqual("IEND"u8) && length == 0) end = true;
            else if ((type[0] & 32) == 0) throw Bad();
            bytes = bytes[(12 + length)..];
        }
        if (!end || !bytes.IsEmpty || pixels.Length == 0) throw Bad();
        pixels.Position = 0;
        using var decoded = new ZLibStream(pixels, CompressionMode.Decompress);
        Span<byte> row = stackalloc byte[1 + 128 * 4];
        for (int i = 0; i < 128; i++)
            if (decoded.ReadAtLeast(row, row.Length, false) != row.Length || row[0] > 4) throw Bad();
        if (decoded.ReadByte() != -1) throw Bad();
    }
}
