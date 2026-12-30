using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;
using WorldProject = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

// Only translations verified by independent native Map Editor saves on both discs.
// The editor can patch a proxy in another group. Never infer a target from an OID,
// a common path, a similar transform, or a guessed region-wide number offset.
internal static class GuestRegionalReplay
{
    private sealed record Disc(string WorldHash, int Oid, string PartHash, string IndexHash);
    private sealed record Pair(int Record, string Code, string Group, string Basis, Disc Pal, Disc Usa)
    {
        internal Disc For(Game game) => game.Region == "Europe" ? Pal : Usa;
    }

    private const int Matrix = 26; // Only the pinned single-record layouts below.
    private const int XYZ = Matrix + 9 * sizeof(float);
    private const int End = XYZ + 3 * sizeof(float);
    private const string Identity = "0000803F0000000000000000000000000000803F0000000000000000000000000000803F";
    // Basis is the 3x3 matrix actually written by the editor after a move.
    // Some placed objects serialize their placement rotation even on a pure translation.
    private static readonly Pair[] Tested =
    [
        // BEGIN VERIFIED PAIRS
        new(2, "i_trainer", "bouncer", "F504353FF104353F00000000F10435BFF504353F0000000000000000000000000000803F",
            new("cbc921d342826bec", 30844, "C326E404BFB1C2D4AE4EC82EACAAF064FAE867E8C74978C5698866ABAD3D3CDB",
                "86B73772D03936E4D423163CAF151D6117C562CCBCF6C8DD91D828C829F6FC16"),
            new("c9600dd0932892f1", 30844, "C326E404BFB1C2D4AE4EC82EACAAF064FAE867E8C74978C5698866ABAD3D3CDB",
                "F419F6281B865F68522DE90C45878118842B033C1BC0879C33AEBB89B504D50D")),
        new(3, "v_ext", "v_bouncer", Identity,
            new("cd379d81af131f1d", 30844, "ABFEADF5D65ADCFD0384457D941CDF40C330B013A0B31C0D5B7C91023CE5FC57",
                "E6614868858A000886914444313B7F2A544BE5883923BF5739B7B3234803014B"),
            new("a2b967885d436dc2", 30844, "6F75E1A28F692FD354C61C538DAA3058E79A79C85D8A8DA205E7A8D7A4846B03",
                "5161DB45EAAB8835749ED626B9A627BB659940039A2975582A66AE31AD680937")),
        new(21, "h_dogfight", "bouncer", "000000000000803F00000000000080BF000000000000000000000000000000000000803F",
            new("4e026f23ea173c2c", 30844, "ADAE558C744A9FE8CB2F8871ED931DB5384D2DE4DA7CB8D881DB622961C227A4",
                "78A45296E40B4509E691D16942CA31AF0910517F5F1B31756571CD59CC835551"),
            new("742dd5ac8caaca29", 30844, "20A5F10BC081BBDF7BC850B04ED46298EE02635FD978E21A3709B77961D2791D",
                "CFE0570CDC556B3A3D217D77CD118973C7090EEA3AF49C2924FA527BEBD5ED8F")),
        // END VERIFIED PAIRS
    ];

    // Independently saved v_ext translations use a placement in the large exterior group,
    // not the template in v_lamp_post. The group IDs belong to the indicated disc only.
    private static readonly Pair VeniceLamps = new(3, "v_ext", "v_ext", "",
        new("cd379d81af131f1d", 155707, "92CC5D3306739C989EBC8D3FFB5A6AD7FCDC7F9CAA054FEABDC8C10843489CCB",
            "E6614868858A000886914444313B7F2A544BE5883923BF5739B7B3234803014B"),
        new("a2b967885d436dc2", 155699, "EACA93440A5DDFF9017BDF5B13CAC3132D667539D5BA9795ECD7C554CB2C567C",
            "5161DB45EAAB8835749ED626B9A627BB659940039A2975582A66AE31AD680937"));

    // Both original groups and their indexes must match the pinned revisions. Identify
    // each standing lamp by its group, record layout and unique original placement.
    private static int[] LampPositions(JsonElement part, byte[] bytes, int group)
    {
        var offsets = new List<int>();
        var poses = new HashSet<string>(StringComparer.Ordinal);
        foreach (var record in part.GetProperty("objects").EnumerateArray())
        {
            if (record.GetProperty("cid").GetInt32() != 8 || record.GetProperty("size").GetInt32() != 79) continue;
            var at = record.GetProperty("offset").GetInt32();
            var data = bytes.AsSpan(at,79);
            if (data[0] != 0 || BinaryPrimitives.ReadInt16LittleEndian(data[1..]) != 8 ||
                BinaryPrimitives.ReadInt32LittleEndian(data[3..]) != record.GetProperty("oid").GetInt32() ||
                BinaryPrimitives.ReadInt32LittleEndian(data[9..]) != 66 ||
                BinaryPrimitives.ReadInt32LittleEndian(data[13..]) != group || data[17] != 255) continue;
            if (!poses.Add(Convert.ToHexString(data[20..68]))) throw new InvalidDataException();
            offsets.Add(at + 56);
        }
        if (offsets.Count != 18) throw new InvalidDataException();
        return offsets.Order().ToArray();
    }

    private static bool TransferLampMoves(byte[] edit, byte[] original, byte[] destination, int[] from, int[] to)
    {
        if (edit.Length != original.Length || !from.SequenceEqual(to) || from.Length == 0) return false;
        int cursor = 0;
        bool moved = false;
        foreach (var at in from)
        {
            // The object ID and group reference differ across releases. Match the rest
            // of each placement exactly, and allow changes only to its three coordinates.
            if (!original.AsSpan(at - 39,62).SequenceEqual(destination.AsSpan(at - 39,62)) ||
                !edit.AsSpan(cursor,at - cursor).SequenceEqual(original.AsSpan(cursor,at - cursor))) return false;
            for (int i = at; i < at + 12; i += sizeof(float))
            {
                var value = BinaryPrimitives.ReadSingleLittleEndian(edit.AsSpan(i));
                if (!float.IsFinite(value)) return false;
                moved |= value != BinaryPrimitives.ReadSingleLittleEndian(original.AsSpan(i));
            }
            cursor = at + 12;
        }
        if (!moved || !edit.AsSpan(cursor).SequenceEqual(original.AsSpan(cursor))) return false;
        foreach (var at in from) edit.AsSpan(at,12).CopyTo(destination.AsSpan(at));
        return true;
    }

    // Discovery only. Prepare rechecks the manifests, hashes and exact edit before writing.
    private static Pair? MatchGroup(World world, string path)
    {
        bool Matches(Pair pair) => world.Record == pair.Record && world.Code == pair.Code &&
            path.EndsWith($" {pair.Group}/Objects.bin", StringComparison.Ordinal);
        return Matches(VeniceLamps) ? VeniceLamps : Tested.SingleOrDefault(Matches);
    }

    internal static int CandidateBytes(ProjectArchive archive, Game source, World world)
    {
        if (world.Code != VeniceLamps.Code && !Tested.Any(rule => rule.Code == world.Code)) return 0;
        if (!UniqueWorld(source,world) || WorldProject.HasPrefabData(archive,source,world)
            || WorldProject.HasAtmosphere(archive,source,world)) return 0;
        var folder = FormattableString.Invariant($"{GuestLevelParts.Root}{source.Region}/{world.Record:D3}/");
        if (!archive.Entries.ContainsKey(folder + "mod.json")) return 0;
        var entries = archive.Entries.Where(k => BelongsTo(k.Key,source,world)).Take(3).ToArray();
        if (entries.Length != 2) return 0;
        var entry = entries.SingleOrDefault(k => k.Key.StartsWith(folder + $"files/Worlds/{world.Code}/World/", StringComparison.Ordinal));
        return entry.Key != null && MatchGroup(world,entry.Key) != null ? entry.Value.Length : 0;
    }

    internal static bool TryReplay(ProjectArchive archive, Game source, World sourceWorld, Game target, out string reason)
    {
        reason = "edition";
        try
        {
            if (archive.Game != "sly3" || archive.Manifest["workspace"]?.ToString() != "slyforge.guest/1"
                || source.Region == target.Region || source.Region is not ("Europe" or "USA")
                || target.Region is not ("Europe" or "USA") || archive.Regions.Count != 2
                || !archive.Regions.Contains(source.Region) || !archive.Regions.Contains(target.Region))
                return false;

            reason = "world";
            if (!UniqueWorld(source, sourceWorld) || !UniqueWorld(target, sourceWorld)) return false;
            var targetWorld = target.Worlds.Single(w => w == sourceWorld);
            var folder = FormattableString.Invariant($"editor/native-worlds/{target.Region}/{targetWorld.Record:D3}/");
            reason = "occupied";
            if (archive.Entries.Keys.Any(k => BelongsTo(k, target, targetWorld))
                || WorldProject.HasAuthoringData(archive, target, targetWorld)) return false;
            reason = "unsupported";
            if (WorldProject.HasPrefabData(archive, source, sourceWorld) || WorldProject.HasAtmosphere(archive, source, sourceWorld))
                return false;
            var input = WorldProject.Read(archive, source, sourceWorld).SingleOrDefault();
            if (input is null || input.Format != 3 || input.Parts.Count != 1
                || archive.Entries.Keys.Count(k => BelongsTo(k, source, sourceWorld)) != 2) return false;
            var (path, edit) = input.Parts.Single();
            var rule = MatchGroup(sourceWorld,path);
            if (rule is null) return false;

            reason = "stock";
            if (input.WorldHash != rule.For(source).WorldHash) return false;
            var original = LoadOriginal(source, rule);
            var destination = LoadOriginal(target, rule);
            if (original.Path != path) return false;
            if (rule == VeniceLamps)
            {
                reason = "edit";
                if (!TransferLampMoves(edit,original.Bytes,destination.Bytes,original.Lamps,destination.Lamps)) return false;
            }
            else
            {
                if (!original.Bytes.AsSpan(Matrix, End - Matrix)
                    .SequenceEqual(destination.Bytes.AsSpan(Matrix, End - Matrix))) return false;

                reason = "edit";
                if (edit.Length != original.Bytes.Length || !edit.AsSpan(0, Matrix).SequenceEqual(original.Bytes.AsSpan(0, Matrix))
                    || !edit.AsSpan(End).SequenceEqual(original.Bytes.AsSpan(End))
                    || Convert.ToHexString(edit.AsSpan(Matrix, XYZ - Matrix)) != rule.Basis) return false;
                var moved = false;
                for (var i = XYZ; i < End; i += sizeof(float))
                {
                    var value = BinaryPrimitives.ReadSingleLittleEndian(edit.AsSpan(i));
                    if (!float.IsFinite(value)) return false;
                    moved |= value != BinaryPrimitives.ReadSingleLittleEndian(original.Bytes.AsSpan(i));
                }
                if (!moved) return false;
                // Keep every byte of the target's own record other than the verified matrix.
                edit.AsSpan(Matrix, End - Matrix).CopyTo(destination.Bytes.AsSpan(Matrix));
            }

            reason = "invalid";
            var metadata = JsonNode.Parse(input.ManifestBytes)!.AsObject();
            if (metadata["worlds"] is not JsonArray { Count: 1 } worlds || worlds[0] is not JsonObject world
                || world["path"]?.ToString() != $"Worlds/{rule.Code}/{rule.Code}.world.json"
                || metadata["dependencies"] is not JsonArray { Count: 0 }) return false;
            metadata["regions"] = new JsonArray(target.Region);
            world["fnv64"] = rule.For(target).WorldHash;
            var entries = new Dictionary<string, byte[]>(StringComparer.Ordinal)
            {
                [folder + "mod.json"] = JsonSerializer.SerializeToUtf8Bytes(metadata),
                [folder + "files/" + destination.Path] = destination.Bytes
            };
            // Validate attachment, target FNV, paths and project limits before mutation.
            var pending = archive.Snapshot();
            if (!pending.ReplaceEntries(folder, entries) || WorldProject.Read(pending, target, targetWorld).Length != 1
                || archive.Entries.Keys.Any(k => BelongsTo(k, target, targetWorld))
                || !archive.ReplaceEntries(folder, entries)) return false;
            reason = "";
            return true;
        }
        catch (Exception e) when (e is IOException or InvalidDataException or UnauthorizedAccessException
            or ArgumentException or JsonException or InvalidOperationException or FormatException or OverflowException
            or KeyNotFoundException or NotSupportedException)
        {
            if (reason != "stock") reason = "invalid";
            return false;
        }
    }

    private static bool UniqueWorld(Game game, World world) => game.Worlds.Contains(world)
        && game.Worlds.Count(w => w.Record == world.Record || w.Code == world.Code) == 1;

    private static bool BelongsTo(string key, Game game, World world)
    {
        var prefix = $"editor/native-worlds/{game.Region}/";
        if (!key.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) return false;
        var record = key.AsSpan(prefix.Length);
        var end = record.IndexOf('/');
        return int.TryParse(end < 0 ? record : record[..end], System.Globalization.NumberStyles.None,
            System.Globalization.CultureInfo.InvariantCulture, out var value) && value == world.Record;
    }

    private static (string Path, byte[] Bytes, int[] Lamps) LoadOriginal(Game game, Pair rule)
    {
        var stock = rule.For(game);
        var indexPath = $"Worlds/{rule.Code}/{rule.Code}.world.json";
        if (!Path.GetFullPath(game.ManifestPath).Equals(Path.GetFullPath(Path.Combine(game.DataDirectory,
            "extraction_manifest.json")), StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException();
        using var installed = JsonDocument.Parse(ReadLocal(game, "extraction_manifest.json", ProjectArchive.MaxEntrySize));
        var metadata = installed.RootElement;
        var world = metadata.GetProperty("worlds").EnumerateArray().Single(w =>
            w.GetProperty("record").GetInt32() == rule.Record || w.GetProperty("code").GetString() == rule.Code);
        if (metadata.GetProperty("game").GetString() != "sly3" || metadata.GetProperty("region").GetString() != game.Region
            || metadata.GetProperty("format").GetString() != "sly3-files" || metadata.GetProperty("format_version").GetInt32() != 3
            || world.GetProperty("code").GetString() != rule.Code || world.GetProperty("record").GetInt32() != rule.Record
            || world.GetProperty("path").GetString() != indexPath) throw new InvalidDataException();
        var indexBytes = ReadLocal(game, indexPath, ProjectArchive.MaxEntrySize);
        using var doc = JsonDocument.Parse(indexBytes);
        var index = doc.RootElement;
        if (index.GetProperty("fnv64").GetString() != stock.WorldHash || index.GetProperty("code").GetString() != rule.Code
            || index.GetProperty("world").GetString() != rule.Code || index.GetProperty("format").GetString() != "sly2-world-parts"
            || index.GetProperty("version").GetInt32() != 1) throw new InvalidDataException();
        var groups = index.GetProperty("groups").EnumerateArray();
        var group = groups.Single(g => g.GetProperty("name").GetString() == "FK$X" + rule.Group);
        var id = group.GetProperty("index").GetInt32();
        var folder = FormattableString.Invariant($"World/{id:D3} {rule.Group}");
        if (id < 0 || group.GetProperty("folder").GetString() != folder
            || groups.Count(g => g.GetProperty("index").GetInt32() == id) != 1) throw new InvalidDataException();
        var parts = index.GetProperty("parts").EnumerateArray();
        var part = parts.Single(p => p.GetProperty("kind").GetString() == "objects" && p.GetProperty("group").GetInt32() == id);
        var file = folder + "/Objects.bin";
        if (rule == VeniceLamps)
        {
            var lampPath = $"Worlds/{rule.Code}/{file}";
            var lampBytes = ReadLocal(game, lampPath, GuestLevelParts.MaxBytes);
            if (part.GetProperty("file").GetString() != file || part.GetProperty("size").GetInt32() != lampBytes.Length ||
                Convert.ToHexString(SHA256.HashData(indexBytes)) != stock.IndexHash ||
                Convert.ToHexString(SHA256.HashData(lampBytes)) != stock.PartHash) throw new InvalidDataException();
            return (lampPath, lampBytes, LampPositions(part,lampBytes,stock.Oid));
        }
        var item = part.GetProperty("objects").EnumerateArray().Single();
        if (part.GetProperty("file").GetString() != file || item.GetProperty("cid").GetInt32() != 94
            || item.GetProperty("class").GetString() != "NEW_PAD_5E (0x5E)"
            || item.GetProperty("oid").GetInt32() != stock.Oid || item.GetProperty("offset").GetInt32() != 2
            || parts.Count(p => p.TryGetProperty("file", out var path) && path.GetString() == file) != 1
            || parts.Sum(p => p.TryGetProperty("objects", out var objects)
                ? objects.EnumerateArray().Count(o => o.GetProperty("oid").GetInt32() == stock.Oid) : 0) != 1)
            throw new InvalidDataException();
        var path = $"Worlds/{rule.Code}/{file}";
        var bytes = ReadLocal(game, path, ProjectArchive.MaxEntrySize);
        if (bytes.Length < End || bytes.Length != part.GetProperty("size").GetInt32()
            || Convert.ToHexString(SHA256.HashData(indexBytes)) != stock.IndexHash
            || Convert.ToHexString(SHA256.HashData(bytes)) != stock.PartHash
            || BinaryPrimitives.ReadUInt16LittleEndian(bytes) != 1 || bytes[2] != 0
            || BinaryPrimitives.ReadInt16LittleEndian(bytes.AsSpan(3)) != 94
            || BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(5)) != stock.Oid
            || BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(11)) + 13 != item.GetProperty("size").GetInt32())
            throw new InvalidDataException();
        return (path, bytes, []);
    }

    private static byte[] ReadLocal(Game game, string path, int limit)
    {
        var current = game.DataDirectory;
        foreach (var segment in ProjectArchive.ValidatePath(path))
        {
            current = Path.Combine(current, segment);
            if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0) throw new InvalidDataException();
        }
        using var file = File.OpenRead(current);
        if (file.Length <= 0 || file.Length > limit) throw new InvalidDataException();
        var bytes = new byte[(int)file.Length];
        file.ReadExactly(bytes);
        return bytes;
    }

    internal static string Describe(string reason, bool english) => (reason, english) switch
    {
        ("", _) => "",
        ("edition", true) => "Choose a C++ project for both Europe and USA, with both editions installed.",
        ("edition", false) => "Kies een C++-project voor Europa en de VS met beide edities geïnstalleerd.",
        ("world", true) => "The same unique level must be available in both editions.",
        ("world", false) => "Hetzelfde niveau moet in beide edities eenduidig beschikbaar zijn.",
        ("occupied", true) => "The other edition already contains edits for this level. They were kept.",
        ("occupied", false) => "De andere editie bevat al bewerkingen voor dit niveau. Die zijn behouden.",
        ("budget", true) => $"This move would exceed the limit of {GuestLevelParts.MaxCount} level files or {GuestLevelParts.MaxTotalMiB} MiB across both editions.",
        ("budget", false) => $"Deze verplaatsing overschrijdt de limiet van {GuestLevelParts.MaxCount} levelbestanden of {GuestLevelParts.MaxTotalMiB} MiB voor beide edities samen.",
        ("stock", true) => "The original level data differs or the object cannot be identified uniquely. Check both installations.",
        ("stock", false) => "De originele levelgegevens wijken af of het object is niet eenduidig herkenbaar. Controleer beide installaties.",
        ("unsupported" or "edit", true) => "Transfer supports verified springboard moves and standing lamp positions in v_ext. Edit other changes separately in each edition.",
        ("unsupported" or "edit", false) => "Je kunt gecontroleerde springplanken en staande lantaarns in v_ext verplaatsen. Bewerk andere wijzigingen per editie.",
        (_, true) => "The level could not be verified. No changes were made.",
        _ => "Het niveau kon niet worden gecontroleerd. Er is niets gewijzigd."
    };
}
