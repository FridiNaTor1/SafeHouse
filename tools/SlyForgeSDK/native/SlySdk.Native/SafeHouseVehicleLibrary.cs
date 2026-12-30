using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using static System.Buffers.Binary.BinaryPrimitives;
using Installation = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

// Editor references to the linked installation. Never add native geometry, script
// bytes, absolute paths or runtime control grants to a project or a mod package.
internal static partial class SafeHouseVehicleLibrary
{
    internal const string ReferencePath = GuestVehicleLink.RefKey;
    internal sealed record Point(float X, float Y, float Z);
    internal sealed record Placement(int GroupIndex, string Group, int Oid, int Mode, Point Position)
    {
        public bool Streamed { get; init; }
    }

    internal sealed record Vehicle(string Region, string World, int WorldRecord, int GroupIndex, string Group,
        int Oid, int ClassId, string Kind, string Control, string WorldHash, Placement[] Placements)
    {
        // Original world coordinates in centimetres. A proxy is a possible start,
        // not an assertion that mission logic has activated this instance.
        public Point? Position => Placements.FirstOrDefault()?.Position;
        public bool CanExtractModel => Placements.Length != 0 && SourcePart.EndsWith("/Objects.bin", StringComparison.Ordinal);
        public int Capacity { get; init; }
        public string SourcePart { get; init; } = "";
    }

    private sealed record Reference(int Version, string Region, string World, int WorldRecord, int GroupIndex,
        int Oid, int ClassId, string WorldHash);
    private static readonly JsonSerializerOptions ReferenceJson = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase, UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow
    };

    private static Reference Identify(Vehicle item) => new(1, item.Region, item.World, item.WorldRecord,
        item.GroupIndex, item.Oid, item.ClassId, item.WorldHash);

    internal static void Store(ProjectArchive archive, Vehicle vehicle) =>
        archive.SetText(ReferencePath, JsonSerializer.Serialize(Identify(vehicle), ReferenceJson));

    internal static Vehicle? Resolve(ProjectArchive archive, IReadOnlyList<Vehicle> vehicles)
    {
        if (!archive.Entries.TryGetValue(ReferencePath, out var data)) return null;
        return Resolve(data,vehicles);
    }

    internal static Vehicle? Resolve(byte[] data, IReadOnlyList<Vehicle> vehicles)
    {
        if (data.Length > 2048) throw new InvalidDataException("Invalid vehicle reference.");
        try
        {
            using var document = JsonDocument.Parse(data, new JsonDocumentOptions { MaxDepth = 2 });
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object || root.EnumerateObject().Count() != 8
                || root.EnumerateObject().Select(field => field.Name).Distinct(StringComparer.Ordinal).Count() != 8)
                throw new InvalidDataException("Invalid vehicle reference fields.");
            var key = root.Deserialize<Reference>(ReferenceJson);
            if (key is not { Version: 1 }) throw new InvalidDataException("Unsupported vehicle reference.");
            // A project may be opened without its game, or with another disc revision.
            return vehicles.SingleOrDefault(vehicle => Identify(vehicle) == key);
        }
        catch (JsonException error) { throw new InvalidDataException("Invalid vehicle reference.", error); }
    }

    internal static string ReferenceHeader(Vehicle vehicle)
    {
        if (vehicle.Region is not ("Europe" or "USA") || vehicle.World.Length == 0
            || !vehicle.World.All(c => char.IsAsciiLetterOrDigit(c) || c == '_')
            || Describe(vehicle.World, vehicle.Group) is not { } profile || vehicle.ClassId != profile.ClassId
            || vehicle.Kind != profile.Kind || vehicle.Control != (vehicle.Placements.Length == 0 ? "template" : profile.Control))
            throw new InvalidDataException("Invalid source vehicle.");
        var header = new StringBuilder(FormattableString.Invariant($$"""
            #pragma once
            // Reference for this game edition. A mission can activate or move an instance later.
            // These IDs and original coordinates grant no access to the game.
            namespace source_vehicle {
            inline constexpr char region[] = "{{vehicle.Region}}";
            inline constexpr char world[] = "{{vehicle.World}}";
            inline constexpr char kind[] = "{{vehicle.Kind}}";
            inline constexpr char control[] = "{{vehicle.Control}}";
            inline constexpr int world_record = {{vehicle.WorldRecord}};
            inline constexpr int group_index = {{vehicle.GroupIndex}};
            inline constexpr int object_id = {{vehicle.Oid}};
            inline constexpr int class_id = {{vehicle.ClassId}};
            inline constexpr int placement_count = {{vehicle.Placements.Length}};
            inline constexpr int instance_capacity = {{vehicle.Capacity}};
            struct placement {
                int group_index, proxy_id, load_mode;
                bool streamed;
                float x_cm, y_cm, z_cm;
            };
            """).ReplaceLineEndings("\n"));
        header.Append('\n');
        if (vehicle.Placements.Length == 0)
            header.Append("inline constexpr const placement* placements = nullptr;\n");
        else
        {
            header.Append("inline constexpr placement placements[] = {\n");
            foreach (var item in vehicle.Placements)
            {
                var point = item.Position;
                var streamed = item.Streamed ? "true" : "false";
                header.Append(FormattableString.Invariant(
                    $"    {{ {item.GroupIndex}, {item.Oid}, {item.Mode}, {streamed}, {Literal(point.X)}, {Literal(point.Y)}, {Literal(point.Z)} }},\n"));
            }
            header.Append("};\n");
        }
        return header.Append("}\n").ToString();

        static string Literal(float number)
        {
            if (!float.IsFinite(number)) throw new InvalidDataException("Invalid source vehicle position.");
            var text = number.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
            return text + (text.Contains('.') || text.Contains('E') ? "f" : ".0f");
        }
    }

    private sealed record Profile(int ClassId, string Kind, string Control);
    // Require both a recognized group and the corresponding binary actor class.
    // 0x31 is shared with ordinary dynamic objects. Stand-ins and set pieces
    // have no implied player controls even when they share a vehicle class.
    private static Profile? Describe(string world, string group) => group switch
    {
        "c_rccar" => new(0x55, "rc-car", world == "m_ext" ? "script" : "player"),
        "rc_chopper" => new(0x31, "rc-helicopter", "script"),
        "o_truck_player" => new(0x51, "dump-truck", "player"),
        "h_biplane_hero_multi" => new(0x52, "biplane", "player"),
        "h_biplane_enemy" => new(0x52, "biplane", "ai"),
        "m_biplane_enemy" => new(0x52, "biplane", "script"),
        "h_raft" => new(0x53, "raft", "player"),
        "p_boat_hero" => new(0x58, "ship", world == "p_at_sea" ? "player" : "script"),
        "p_boat_galleon_medium" or "p_boat_galleon_small_battle" =>
            new(0x58, "ship", world == "p_at_sea" ? "ai" : "script"),
        "p_boat_galleon_medium_standin" => new(0x58, "ship", "script"),
        _ => null
    };

    internal static Vehicle[] Read(Installation game, CancellationToken token = default)
    {
        var result = new List<Vehicle>();
        foreach (var world in game.Worlds.OrderBy(item => item.Record))
        {
            token.ThrowIfCancellationRequested();
            if (world.Code is "o_quarry" or "h_ext" or "h_sewer" or "h_dogfight" or "c_ext" or "c_intro"
                or "c_tilt_hall" or "p_ext" or "p_at_sea" or "p_dive" or "p_island_map" or "m_ext")
                result.AddRange(ReadWorld(game, world, token));
        }
        return result.ToArray();
    }

    private sealed record Group(int Index, string Name, int Link, bool IsLevel, bool Streamed, int Capacity);
    private sealed record Actor(Group Group, Profile Profile, int Oid, string Part)
    {
        internal readonly List<Placement> Starts = [];
    }

    private static Vehicle[] ReadWorld(Installation game, World world, CancellationToken token)
    {
        var directory = Path.Combine(game.DataDirectory, "Worlds", world.Code);
        RequireDirectory(Path.Combine(game.DataDirectory, "Worlds"));
        RequireDirectory(directory);
        using var document = JsonDocument.Parse(ReadPart(directory, world.Code + ".world.json"));
        var index = document.RootElement;
        if (index.GetProperty("format").GetString() != "sly2-world-parts" || index.GetProperty("version").GetInt32() != 1
            || index.GetProperty("code").GetString() != world.Code || index.GetProperty("world").GetString() != world.Code
            || index.GetProperty("fnv64").GetString() is not { Length: 16 } hash || !hash.All(char.IsAsciiHexDigit))
            throw new InvalidDataException($"Invalid world index for {world.Code}.");
        var groups = ReadGroups(directory, index.GetProperty("groups"));
        var parts = index.GetProperty("parts").EnumerateArray().Where(p => p.TryGetProperty("group", out _))
            .ToLookup(p => p.GetProperty("group").GetInt32());
        var actors = new Dictionary<int, Actor>();
        foreach (var group in groups)
        {
            if (Describe(world.Code, group.Name) is not { } profile) continue;
            token.ThrowIfCancellationRequested();
            var objects = parts[group.Index].SingleOrDefault(p => p.GetProperty("kind").GetString() == "objects");
            var bulk = objects.ValueKind == JsonValueKind.Undefined;
            var part = bulk ? parts[group.Index].Single(p => p.GetProperty("kind").GetString() == "bulk") : objects;
            var file = PartPath(group, part, bulk ? "Bulk.bin" : "Objects.bin");
            var bytes = ReadPart(directory, file, part.GetProperty("size").GetInt32());
            // These original models are single-root groups. Unsplit groups
            // have their actor list at the very end of the aligned bulk block.
            var oid = bulk ? BulkActor(bytes, group, profile) : SingleActor(bytes, part, profile.ClassId);
            if (oid <= 0 || !actors.TryAdd(group.Link, new(group, profile, oid, $"Worlds/{world.Code}/{file}")))
                throw new InvalidDataException($"Ambiguous vehicle in {world.Code}/{group.Name}.");
        }

        // Match the proxy's group link (not necessarily the actor OID) to its
        // source. Nested instances do not have absolute world coordinates here.
        foreach (var group in groups.Where(group => group.IsLevel))
        {
            token.ThrowIfCancellationRequested();
            foreach (var part in parts[group.Index])
            {
                if (part.GetProperty("kind").GetString() != "objects" || !part.TryGetProperty("objects", out var entries)
                    || !entries.EnumerateArray().Any(IsProxy)) continue;
                var file = PartPath(group, part, "Objects.bin");
                var bytes = ReadPart(directory, file, part.GetProperty("size").GetInt32());
                if (bytes.Length < 2 || ReadInt16LittleEndian(bytes) != entries.GetArrayLength())
                    throw new InvalidDataException($"Invalid object count in {file}.");
                foreach (var entry in entries.EnumerateArray().Where(IsProxy))
                {
                    var body = Body(bytes, entry, 8);
                    if (body.Length < 60) throw new InvalidDataException($"Incomplete placement in {file}.");
                    if (!actors.TryGetValue(ReadInt32LittleEndian(body), out var actor) || ReadInt16LittleEndian(body[5..]) != -1) continue;
                    var mode = unchecked((sbyte)body[4]);
                    var position = new Point(ReadSingleLittleEndian(body[43..]), ReadSingleLittleEndian(body[47..]),
                        ReadSingleLittleEndian(body[51..]));
                    if (!float.IsFinite(position.X) || !float.IsFinite(position.Y) || !float.IsFinite(position.Z))
                        throw new InvalidDataException($"Invalid vehicle position in {file}.");
                    actor.Starts.Add(new(group.Index, group.Name, entry.GetProperty("oid").GetInt32(), mode, position)
                    {
                        Streamed = mode > 0 || (mode == -1 && actor.Group.Streamed)
                    });
                }
            }
        }
        return actors.Values.OrderBy(actor => actor.Group.Index).Select(actor => new Vehicle(game.Region, world.Code,
            world.Record, actor.Group.Index, actor.Group.Name, actor.Oid, actor.Profile.ClassId, actor.Profile.Kind,
            actor.Starts.Count == 0 ? "template" : actor.Profile.Control, hash,
            actor.Starts.OrderBy(p => p.Streamed).ThenByDescending(p => p.Oid == actor.Oid).ToArray())
        {
            Capacity = actor.Group.Capacity, SourcePart = actor.Part
        }).ToArray();

        static bool IsProxy(JsonElement entry) => entry.GetProperty("cid").GetInt32() == 8;
    }

    private static Group[] ReadGroups(string directory, JsonElement groups)
    {
        // The variable-length header ends with a signed count, followed by
        // fixed 88-byte group records in the same order as the world index.
        var data = ReadPart(directory, "World/Groups.bin");
        var count = groups.GetArrayLength();
        var offset = data.Length - 88 * count;
        if (count is < 1 or > short.MaxValue || offset < 2 || ReadInt16LittleEndian(data.AsSpan(offset - 2)) != count)
            throw new InvalidDataException("Invalid world group count.");
        var result = new Group[count];
        int i = 0;
        foreach (var group in groups.EnumerateArray())
        {
            var row = data.AsSpan(offset + 88 * i, 88);
            var name = group.GetProperty("name").GetString()!;
            var end = row[..64].IndexOf((byte)0);
            if (group.GetProperty("index").GetInt32() != i || Encoding.ASCII.GetString(row[..(end < 0 ? 64 : end)]) != name)
                throw new InvalidDataException("World group index and records disagree.");
            result[i] = new(i, name.StartsWith("FK$X", StringComparison.Ordinal) ? name[4..] : name,
                ReadInt32LittleEndian(row[72..]), ReadInt32LittleEndian(row[64..]) != 0,
                ReadInt32LittleEndian(row[68..]) != 0, ReadInt32LittleEndian(row[80..]));
            i++;
        }
        return result;
    }

    private static int SingleActor(byte[] bytes, JsonElement part, int cid)
    {
        var items = part.GetProperty("objects");
        if (bytes.Length < 2 || ReadInt16LittleEndian(bytes) != 1 || items.GetArrayLength() != 1
            || items[0].GetProperty("offset").GetInt32() != 2 || Body(bytes, items[0], cid).IsEmpty
            || bytes.Length - 2 - items[0].GetProperty("size").GetInt32() >= 16)
            throw new InvalidDataException("Invalid vehicle actor record.");
        return items[0].GetProperty("oid").GetInt32();
    }

    private static int BulkActor(ReadOnlySpan<byte> bytes, Group group, Profile profile)
    {
        // Only accept one complete unfiltered actor matching this group's ID,
        // its class, frame zero and the exact aligned end of the binary part.
        int oid = 0;
        for (int i = 8; i <= bytes.Length - 16; i += 4)
        {
            var record = bytes[i..];
            if (ReadInt16LittleEndian(record) != 1 || record[2] != 0 || ReadInt16LittleEndian(record[3..]) != profile.ClassId
                || ReadInt32LittleEndian(record[5..]) != group.Link || ReadInt16LittleEndian(record[9..]) != 0) continue;
            int size = ReadInt32LittleEndian(record[11..]);
            if (size <= 0 || record.Length - 15 - size is < 0 or >= 16) continue;
            if (oid != 0) throw new InvalidDataException("Ambiguous vehicle bulk record.");
            oid = group.Link;
        }
        return oid;
    }

    private static ReadOnlySpan<byte> Body(ReadOnlySpan<byte> bytes, JsonElement entry, int cid)
    {
        int start = entry.GetProperty("offset").GetInt32(), size = entry.GetProperty("size").GetInt32();
        if (start < 2 || size < 13 || start > bytes.Length - size) throw new InvalidDataException("Invalid object range.");
        var record = bytes.Slice(start, size);
        int h = record[0] == 1 ? 3 + record[1] * 2 + record[2] * 4 : 1;
        if (size < h + 12 || entry.GetProperty("cid").GetInt32() != cid || ReadInt16LittleEndian(record[h..]) != cid
            || ReadInt32LittleEndian(record[(h + 2)..]) != entry.GetProperty("oid").GetInt32()
            || ReadInt32LittleEndian(record[(h + 8)..]) != size - h - 12)
            throw new InvalidDataException("Object header does not match the world index.");
        return record[(h + 12)..];
    }

    private static string PartPath(Group group, JsonElement part, string file)
    {
        if (group.Name.Length == 0 || !group.Name.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-'))
            throw new InvalidDataException("Invalid vehicle group name.");
        var expected = FormattableString.Invariant($"World/{group.Index:D3} {group.Name}/{file}");
        if (part.GetProperty("file").GetString() != expected) throw new InvalidDataException("Invalid vehicle part path.");
        return expected;
    }

    private static void RequireDirectory(string path)
    {
        if ((File.GetAttributes(path) & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory)
            throw new InvalidDataException("Vehicle data must use original world directories.");
    }

    private static byte[] ReadPart(string directory, string relative, int? size = null)
    {
        var path = directory;
        foreach (var piece in relative.Split('/'))
        {
            RequireDirectory(path);
            path = Path.Combine(path, piece);
        }
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("A linked vehicle file is not supported.");
        using var stream = File.OpenRead(path);
        if (stream.Length is < 1 or > 16 * 1024 * 1024 || (size.HasValue && stream.Length != size))
            throw new InvalidDataException($"Invalid vehicle file length for {relative}.");
        var bytes = new byte[(int)stream.Length];
        stream.ReadExactly(bytes);
        return bytes;
    }
}
