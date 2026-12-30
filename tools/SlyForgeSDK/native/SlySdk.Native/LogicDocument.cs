using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal sealed class LogicObject
{
    [JsonRequired] public string Id { get; set; } = "";
    [JsonRequired] public string Name { get; set; } = "";
    [JsonRequired] public string Asset { get; set; } = "";
    [JsonRequired] public double X { get; set; }
    [JsonRequired] public double Y { get; set; }
    [JsonRequired] public double Z { get; set; }
    [JsonRequired] public double Yaw { get; set; }
}

internal sealed class LogicNode
{
    [JsonRequired] public string Id { get; set; } = "";
    [JsonRequired] public LogicKind Kind { get; set; }
    [JsonRequired] public string Target { get; set; } = "";
    [JsonRequired] public string Text { get; set; } = "";
    [JsonRequired] public double Value { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public double B { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public double C { get; set; }
    // Keep existing documents and their generated programs byte-compatible.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public double Duration { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool FixedArea { get; set; }
    [JsonRequired] public double X { get; set; }
    [JsonRequired] public double Y { get; set; }
}

internal sealed record LogicWire(string From, string Output, string To, string Input);

internal sealed partial class LogicDocument
{
    internal const string Entry = "editor/logic.json";
    internal const int MaxObjects = 16, MaxNodes = 128, MaxWires = 384, MaxMessage = 48;
    internal const string AssetRoot = "files/assets/mod/";
    private static readonly JsonSerializerOptions Options = new()
    {
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        RespectRequiredConstructorParameters = true,
        RespectNullableAnnotations = true,
        MaxDepth = 12,
        Converters = { new JsonStringEnumConverter<LogicKind>(allowIntegerValues: false) }
    };

    [JsonRequired] public int Format { get; set; } = 1;
    [JsonRequired] public string Name { get; set; } = "My logic";
    [JsonRequired] public string Author { get; set; } = "Creator";
    [JsonRequired] public string PackageId { get; set; } = "logic-" + Guid.NewGuid().ToString("N");
    [JsonRequired] public string Version { get; set; } = "1.0.0";
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public string? Hud { get; set; }
    [JsonRequired] public List<LogicObject> Objects { get; set; } = [];
    [JsonRequired] public List<LogicNode> Nodes { get; set; } = [];
    [JsonRequired] public List<LogicWire> Wires { get; set; } = [];
    [JsonIgnore] public Dictionary<string, byte[]> Assets { get; set; } = new(StringComparer.Ordinal);

    // Include the content hashes in undo/dirty comparisons. Never put base64 or
    // an absolute source path in the document. Each GLB has its own archive entry.
    internal byte[] Encode()
    {
        var root = JsonSerializer.SerializeToNode(this, Options)!.AsObject();
        var hashes = new JsonObject();
        foreach (var (path, data) in Assets.OrderBy(row => row.Key, StringComparer.Ordinal))
            hashes[path] = GuestWorkspace.Hash(data);
        root["AssetHashes"] = hashes;
        WriteModelIndex(root);
        var encoded = JsonSerializer.SerializeToUtf8Bytes(root, Options);
        if (encoded.Length > 262144) throw new InvalidDataException("Logic project exceeds 256 KiB.");
        return encoded;
    }

    internal LogicDocument Clone() => new()
    {
        Format = Format, Hud = Hud, Name = Name, Author = Author, Version = Version, PackageId = PackageId,
        Objects = Objects.Select(o => new LogicObject
            { Id = o.Id, Name = o.Name, Asset = o.Asset, X = o.X, Y = o.Y, Z = o.Z, Yaw = o.Yaw }).ToList(),
        Nodes = Nodes.Select(n => new LogicNode
            { Id = n.Id, Kind = n.Kind, Target = n.Target, Text = n.Text, Value = n.Value, B = n.B, C = n.C, Duration = n.Duration, FixedArea = n.FixedArea, X = n.X, Y = n.Y }).ToList(),
        Wires = [.. Wires],
        modelSources = new(modelSources, StringComparer.Ordinal),
        Assets = Assets.ToDictionary(row => row.Key, row => row.Value.ToArray(), StringComparer.Ordinal)
    };

    internal static LogicDocument Read(byte[] data, IReadOnlyDictionary<string, byte[]> entries, bool nl)
    {
        try
        {
            if (data.Length is 0 or > 262144) throw new JsonException();
            var root = GuestLibrary.Object(data, 12); // also forces duplicate-key checks at every depth
            if (root["AssetHashes"] is not JsonObject hashes || hashes.Count > GuestLibrary.MaxPrivateAssets)
                throw new JsonException();
            root.Remove("AssetHashes");
            var sourceIndex = root["ModelSources"];
            root.Remove("ModelSources");
            var document = root.Deserialize<LogicDocument>(Options) ?? throw new JsonException();
            foreach (var (key, digest) in hashes)
            {
                if (!ValidAsset(key) || !entries.TryGetValue(key, out var glb) || glb.Length > 1024 * 1024 ||
                    digest?.GetValue<string>() != GuestWorkspace.Hash(glb))
                    throw new InvalidDataException(nl ? "Een eigen model ontbreekt of is buiten dit project gewijzigd."
                        : "A private model is missing or has changed outside this project.");
                document.Assets.Add(key, glb.ToArray());
            }
            document.ReadModelIndex(sourceIndex, entries, nl);
            document.CheckStructure(nl);
            return document;
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or ArgumentException or FormatException or OverflowException)
        {
            throw new InvalidDataException(nl ? "Het logische schema is ongeldig of onvolledig."
                : "The logic document is invalid or incomplete.", ex);
        }
    }

    internal static bool ValidId(string? value) => value is { Length: > 0 and <= 48 } &&
        Regex.IsMatch(value, @"\A[a-z][a-z0-9_-]*\z", RegexOptions.CultureInvariant);
    internal static bool ValidAsset(string? path) => path is { Length: > 0 and <= 70 } &&
        path.EndsWith(".glb", StringComparison.Ordinal) && GuestLibrary.AssetName(path);

    // Drafts can lack a connection or a chosen object. They cannot carry
    // ambiguous identifiers, unchecked file names, unbounded data or code.
    internal void CheckStructure(bool nl)
    {
        void Check(bool ok, string dutch, string english)
        {
            if (!ok) throw new InvalidDataException(nl ? dutch : english);
        }
        static bool Text(string? text, int limit) => text != null && text.Length <= limit &&
            !text.Any(char.IsControl) && text.EnumerateRunes().All(rune => rune.Value != 0xfffd);
        static bool Coordinate(double value) => double.IsFinite(value) && Math.Abs(value) <= 1_000_000;
        Check(Format == 1, "Onbekende documentversie.", "Unknown logic document version.");
        Check(PackageId != null && PackageId.Length <= 64 && GuestLibrary.ValidId(PackageId) &&
            Regex.IsMatch(PackageId, @"\Alogic-[a-z0-9][a-z0-9_-]*\z"),
            "Kies een pakket-id die met logic- begint.", "Choose a package ID starting with logic-.");
        Check(Text(Name, 96) && Text(Author, 96) && Text(Version, 64),
            "Controleer naam, maker en versie.", "Check the name, author and version.");
        if (Objects == null || Nodes == null || Wires == null || Assets == null ||
            Objects.Count > MaxObjects || Nodes.Count > MaxNodes || Wires.Count > MaxWires || Assets.Count > GuestLibrary.MaxPrivateAssets)
            throw new InvalidDataException(nl ? "Gebruik maximaal 16 objecten, 128 blokken, 384 verbindingen en 32 modellen."
                : "Use up to 16 objects, 128 nodes, 384 connections and 32 models.");
        var ids = new HashSet<string>(StringComparer.Ordinal);
        foreach (var o in Objects)
            Check(o != null && ValidId(o.Id) && ids.Add(o.Id) && Text(o.Name, 96) &&
                (o.Asset == "" || ValidAsset(o.Asset)) && Coordinate(o.X) && Coordinate(o.Y) && Coordinate(o.Z) && Coordinate(o.Yaw),
                "Controleer de unieke object-id, modelnaam en positie.", "Check the unique object ID, model name and position.");
        ids.Clear();
        foreach (var n in Nodes)
            Check(n != null && ValidId(n.Id) && ids.Add(n.Id) && Enum.IsDefined(n.Kind) &&
                (n.Target == "" || ValidId(n.Target)) && Text(n.Text, 256) && Coordinate(n.Value) && Coordinate(n.B) && Coordinate(n.C) && double.IsFinite(n.Duration) &&
                Coordinate(n.X) && Coordinate(n.Y), "Controleer de unieke blok-id, het doel en de waarden.",
                "Check the unique node ID, target and values.");
        foreach (var w in Wires)
            Check(w != null && ValidId(w.From) && ValidId(w.Output) && ValidId(w.To) && ValidId(w.Input),
                "Een verbinding bevat een ongeldige naam.", "A connection has an invalid name.");
        LogicHud.Check(this, nl);
        LogicAssets.Check(this, nl);
    }

    internal LogicProblem[] Problems(bool nl)
    {
        try { CheckStructure(nl); }
        catch (InvalidDataException ex) { return [new(ex.Message)]; }
        return LogicGraph.Problems(this, nl).ToArray();
    }

    internal string[] Validate(bool nl) => Problems(nl).Select(p => p.Describe()).ToArray();
}
