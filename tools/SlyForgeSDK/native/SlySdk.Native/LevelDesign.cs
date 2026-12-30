using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

internal readonly record struct LevelCell([property:JsonRequired] int X, [property:JsonRequired] int Y);

internal sealed class LevelNpc
{
    [JsonRequired] public int Id { get; set; }
    [JsonRequired] public string Kind { get; set; } = "guard";
    [JsonRequired] public int X { get; set; }
    [JsonRequired] public int Y { get; set; }
    [JsonRequired] public List<LevelCell> Route { get; set; } = [];
}

// The project and the temporary test world use the same grid. The game places
// cell (32,32) at the origin. Rows go down, so world Y decreases on each row.
internal sealed class LevelDesign
{
    internal const string Entry = "data/LevelDesign.json";
    internal const string Variable = "SLY3_LEVEL_DESIGN";
    internal const int Size = 64, MaxNpcs = 16, MaxRoute = 32, MaxBytes = 64 * 1024;
    [JsonRequired] public int Version { get; set; } = 1;
    [JsonRequired] public string Base { get; set; } = "empty";
    [JsonRequired] public string[] Land { get; set; } = Enumerable.Repeat(new string('.',Size),Size).ToArray();
    [JsonRequired] public LevelCell? Spawn { get; set; }
    [JsonRequired] public List<LevelNpc> Npcs { get; set; } = [];

    private static readonly JsonSerializerOptions Format = new() {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase, MaxDepth = 8,
        RespectNullableAnnotations = true, RespectRequiredConstructorParameters = true,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow
    };

    internal bool IsLand(int x, int y) => (uint)x < Size && (uint)y < Size && Land[y][x] == '#';
    internal int CountLand() => Land.Sum(row => row.Count(c => c == '#'));

    internal bool Paint(LevelCell p, char tile)
    {
        if (tile is not ('#' or '.' or 'X') || (uint)p.X >= Size || (uint)p.Y >= Size || Land[p.Y][p.X] == tile) return false;
        if (tile != '#' && (!IsLand(p.X,p.Y) || Spawn == p || Npcs.Any(npc => !LevelNpcPaths.CanWalk(this,npc,p)))) return false;
        var row = Land[p.Y].ToCharArray();
        row[p.X] = tile;
        Land[p.Y] = new string(row);
        if (tile == '#') Spawn ??= p;
        return true;
    }

    internal byte[] Encode() => JsonSerializer.SerializeToUtf8Bytes(this,Format);

    internal static LevelDesign Read(ReadOnlySpan<byte> bytes, bool dutch, bool playable = false)
    {
        string Text(string nl,string en) => dutch ? nl : en;
        var error = Text("Ongeldig levelbestand. Controleer het rooster, het startpunt en de NPC-routes.",
            "Invalid level file. Check the grid, spawn point and NPC routes.");
        if (bytes.Length > MaxBytes) throw new InvalidDataException(error);
        if (bytes.StartsWith(Encoding.UTF8.Preamble)) bytes = bytes[Encoding.UTF8.Preamble.Length..];
        LevelDesign level;
        try
        {
            // Reject ambiguous keys before canonicalizing JSON for the native reader.
            var input = new Utf8JsonReader(bytes,new JsonReaderOptions { MaxDepth = Format.MaxDepth });
            var keys = new Stack<HashSet<string>>();
            while (input.Read())
                switch (input.TokenType)
                {
                    case JsonTokenType.StartObject: keys.Push(new(StringComparer.Ordinal)); break;
                    case JsonTokenType.EndObject: keys.Pop(); break;
                    case JsonTokenType.PropertyName when !keys.Peek().Add(input.GetString()!): throw new JsonException();
                }
            level = JsonSerializer.Deserialize<LevelDesign>(bytes,Format) ?? throw new JsonException();
        }
        catch (JsonException cause) { throw new InvalidDataException(error,cause); }

        if (level.Version != 1 || level.Base is not ("empty" or "water") ||
            level.Land is not { Length:Size } || level.Land.Any(row => row is not { Length:Size } ||
                row.Any(c => c is not ('.' or '#' or 'X'))) || level.Npcs is not { Count: <= MaxNpcs })
            throw new InvalidDataException(error);
        var occupied = new HashSet<LevelCell>();
        if (level.Spawn is { } start)
        {
            if (!level.IsLand(start.X,start.Y)) throw new InvalidDataException(error);
            occupied.Add(start);
        }
        else if (playable || level.Land.Any(row => row.Any(c => c != '.')))
            throw new InvalidDataException(Text("Teken eerst land. Je eerste streek plaatst het startpunt.",
                "Draw land first. The first stroke places the spawn point."));
        var ids = new HashSet<int>();
        foreach (var npc in level.Npcs)
            if (npc == null || npc.Id <= 0 || !ids.Add(npc.Id) || npc.Kind is not ("guard" or "endo" or "ecto") ||
                !occupied.Add(new(npc.X,npc.Y)) || npc.Route is not { Count: <= MaxRoute } ||
                !LevelNpcPaths.CanWalk(level,npc))
                throw new InvalidDataException(error);
        return level;
    }
}
