using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// The optional file is the only explicit v2 marker. Validation reads the exact
// text. Only a deliberate change in the inspector should call Encode.
internal static class GuestShaderPipeline
{
    private static readonly UTF8Encoding Utf8 = new(false, true);
    private static readonly JsonObject Metadata = JsonNode.Parse(ShaderCatalog.PipelineJson)!.AsObject();
    private static HashSet<string> Ids(string group) => Metadata[group]!.AsArray()
        .Select(p => p!["id"]!.GetValue<string>()).ToHashSet(StringComparer.Ordinal);
    private static readonly HashSet<string> Techniques = Ids("techniques"), Passes = Ids("passes"), DebugViews = Ids("debug");
    private static readonly Dictionary<string, (double Min, double Max, double Default, bool Discrete)> Parameters =
        Metadata["params"]!.AsArray().ToDictionary(p => p!["id"]!.GetValue<string>(),
            p => (p!["min"]!.GetValue<double>(), p["max"]!.GetValue<double>(), p["default"]!.GetValue<double>(),
                  p["choices"] is JsonArray),
            StringComparer.Ordinal);

    internal static JsonObject Schema => (JsonObject)Metadata.DeepClone();
    internal static string Defaults => Encode(Metadata["defaults"]!.AsObject());

    internal static bool ValidLut(string? value) =>
        value is { Length: 4374 } && value.AsSpan().IndexOfAnyExcept("0123456789abcdef".AsSpan()) < 0;

    // Row order is part of the v2 file format. XYZ and radius use centimetres.
    // The points remain authored data even with lighting or the pass disabled.
    private static readonly (string Field,int Min,int Max)[] PointColumns = [
        ("id",1,65535), ("world",0,39), ("x",-1000000,1000000), ("y",-1000000,1000000),
        ("z",-1000000,1000000), ("radius",10,1200), ("red",0,255), ("green",0,255),
        ("blue",0,255), ("power",1,200)
    ];
    internal static (string Field,int Min,int Max) PointBounds(int index) => PointColumns[index];

    // Virtual keys are never filesystem paths. Their ordinal order also
    // determines the numeric source IDs used in native compiler diagnostics.
    internal static bool ValidLibraryName(string key) =>
        key.Length is >= 10 and <= 41 && key.StartsWith("lib/",StringComparison.Ordinal) &&
        key.EndsWith(".glsl",StringComparison.Ordinal) && key[4] is >= 'a' and <= 'z' &&
        key.AsSpan(4,key.Length-9).IndexOfAnyExcept("abcdefghijklmnopqrstuvwxyz0123456789_")<0;

    internal static SortedDictionary<string,string> Libraries(JsonObject pipeline)
    {
        var result = new SortedDictionary<string,string>(StringComparer.Ordinal);
        if (!pipeline.ContainsKey("libraries")) return result;
        if (pipeline["libraries"] is not JsonObject { Count: <= 8 } libs)
            throw Error("Expected an object with at most eight libraries.");
        foreach (var (key,node) in libs) {
            if (!ValidLibraryName(key) || node is not JsonValue data ||
                !data.TryGetValue<string>(out string? text) || text==null || text.Contains('\uFEFF') || text.Contains('\0'))
                throw Error("Expected UTF-8 library text at lib/name.glsl without BOM or NUL.");
            result.Add(key,text);
        }
        return result;
    }

    internal static string Encode(JsonObject pipeline)
    {
        var text = pipeline.ContainsKey("points") || pipeline.ContainsKey("lut")
            ? pipeline.ToJsonString()
            : pipeline.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n";
        _ = Parse(text);
        return text;
    }

    internal static Dictionary<string,double> Values(JsonObject pipeline)
    {
        var values = Parameters.ToDictionary(p => p.Key, p => p.Value.Default, StringComparer.Ordinal);
        foreach (var (key, value) in pipeline["params"]!.AsObject())
            values[key] = JsonSerializer.SerializeToElement(value).GetDouble();
        return values;
    }

    private static InvalidDataException Error(string reason, int line=1, int column=1) =>
        new($"{GuestShaders.Pipeline}:{line}:{column}: {reason}");

    // Validate outer shape and all four strings before accepting a v2 package
    // into the SDK library. Object forces duplicate-key checks at every depth.
    internal static int ValidatePack(ReadOnlySpan<byte> bytes)
    {
        var packs = GuestLibrary.Object(bytes.ToArray(), 4);
        if (packs.Count is < 1 or > 16) throw Error("Invalid shader pack count.");
        foreach (var (id, value) in packs)
        {
            if (id.Length is < 1 or > 31 || id[0]=='-' || id.Any(c => !(c is >= 'a' and <= 'z' or >= '0' and <= '9' or '-')) ||
                value is not JsonObject { Count:4 } stages)
                throw Error("Invalid shader pack.");
            var files = new SortedDictionary<string,string>(StringComparer.Ordinal);
            foreach (var name in GuestShaders.Stages.Append(GuestShaders.Pipeline))
            {
                if (stages[name[4..]] is not JsonValue data || !data.TryGetValue<string>(out string? text) || text==null)
                    throw Error("Expected source text in " + name + ".");
                files.Add(name[4..], GuestShaders.ReadStage(name, Utf8.GetBytes(text)));
            }
            GuestShaderLibraries.Check(files);
        }
        return packs.Count;
    }

    internal static JsonObject Parse(string text)
    {
        try {
            if (Utf8.GetByteCount(text) > GuestShaders.MaxFileBytes)
                throw Error("16 KiB maximum, including UTF-8 BOM.");
            if (text.StartsWith('\uFEFF')) text=text[1..];
            if (text.StartsWith('\uFEFF')) throw Error("Repeated UTF-8 BOM.");
            return ParseBytes(Utf8.GetBytes(text));
        }
        catch (EncoderFallbackException) { throw Error("Invalid UTF-8."); }
    }

    private static JsonObject ParseBytes(byte[] bytes)
    {
        // Validate before creating a DOM. Duplicate keys, including escaped
        // equivalents, must never be collapsed by a last-value-wins parser.
        var r = new Utf8JsonReader(bytes, new JsonReaderOptions { MaxDepth = 4 });
        void Require(bool ok, long offset, string reason)
        {
            if (ok) return;
            var prefix = bytes.AsSpan(0, (int)offset);
            int line = 1 + prefix.Count((byte)'\n');
            int column = 1 + Utf8.GetCharCount(prefix[(prefix.LastIndexOf((byte)'\n')+1)..]);
            throw Error(reason, line, column);
        }
        try {
            Require(r.Read() && r.TokenType == JsonTokenType.StartObject, r.TokenStartIndex, "Expected a pipeline object.");
            HashSet<string> fields = new(StringComparer.Ordinal);
            while (r.Read() && r.TokenType != JsonTokenType.EndObject) {
                var name = r.GetString()!;
                Require(fields.Add(name), r.TokenStartIndex, "Duplicate pipeline field.");
                Require(r.Read(), r.TokenStartIndex, "Missing pipeline field value.");
                switch (name) {
                    case "version":
                        Require(r.TokenType == JsonTokenType.Number && r.ValueSpan.SequenceEqual("2"u8),
                            r.TokenStartIndex, "Expected integer version 2.");
                        break;
                    case "technique":
                    case "debug":
                        var ids = name=="debug" ? DebugViews : Techniques;
                        Require(r.TokenType == JsonTokenType.String && ids.Contains(r.GetString()!),
                            r.TokenStartIndex, "Unknown pipeline " + name + ".");
                        break;
                    case "passes":
                        Require(r.TokenType == JsonTokenType.StartArray, r.TokenStartIndex, "Expected a pass list.");
                        HashSet<string> passes = new(StringComparer.Ordinal);
                        while (r.Read() && r.TokenType != JsonTokenType.EndArray) {
                            Require(r.TokenType == JsonTokenType.String && Passes.Contains(r.GetString()!),
                                r.TokenStartIndex, "Unknown pipeline pass.");
                            var id = r.GetString()!;
                            Require(passes.Add(id), r.TokenStartIndex, "Duplicate pipeline pass.");
                            Require(id!="look" || passes.Count==1, r.TokenStartIndex, "The look pass must be first.");
                        }
                        Require(passes.Count!=0, r.TokenStartIndex, "At least one pass is required.");
                        break;
                    case "params":
                        Require(r.TokenType == JsonTokenType.StartObject, r.TokenStartIndex, "Expected a params object.");
                        HashSet<string> keys = new(StringComparer.Ordinal);
                        while (r.Read() && r.TokenType != JsonTokenType.EndObject) {
                            var key = r.GetString()!;
                            Require(keys.Add(key), r.TokenStartIndex, "Duplicate parameter.");
                            Require(Parameters.TryGetValue(key,out var bounds), r.TokenStartIndex, "Unknown parameter.");
                            Require(r.Read() && r.TokenType==JsonTokenType.Number && r.TryGetDouble(out double n) &&
                                double.IsFinite(n) && n>=bounds.Min && n<=bounds.Max &&
                                (!bounds.Discrete || n==Math.Truncate(n)), r.TokenStartIndex,
                                $"Expected {key} in [{bounds.Min}, {bounds.Max}]." +
                                (bounds.Discrete ? " Select an integer choice." : ""));
                        }
                        break;
                    case "lut":
                        Require(r.TokenType == JsonTokenType.String && ValidLut(r.GetString()), r.TokenStartIndex,
                            "Expected a 9 × 9 × 9 colour table of 729 lowercase RRGGBB entries.");
                        break;
                    case "points":
                        Require(r.TokenType==JsonTokenType.StartArray, r.TokenStartIndex, "Expected an array of light points.");
                        HashSet<int> pointIds = [];
                        int row=0;
                        while (r.Read() && r.TokenType!=JsonTokenType.EndArray) {
                            Require(++row<=128, r.TokenStartIndex, "Use at most 128 light points.");
                            Require(r.TokenType==JsonTokenType.StartArray, r.TokenStartIndex, "Expected a light point row.");
                            int rgb=0;
                            for (int col=0; col<PointColumns.Length; ++col) {
                                var field=PointColumns[col];
                                int value=0;
                                // Inspect the exact token before any DOM or floating-point conversion.
                                if (!r.Read() || r.TokenType!=JsonTokenType.Number || r.ValueSpan.SequenceEqual("-0"u8) ||
                                    r.ValueSpan.IndexOfAny((byte)'.',(byte)'e',(byte)'E')>=0 ||
                                    !r.TryGetInt32(out value) || value<field.Min || value>field.Max)
                                    Require(false,r.TokenStartIndex,
                                        $"Point {row}, {field.Field}: expected an integer in [{field.Min}, {field.Max}] without -0, decimals or exponent.");
                                if (col==0 && !pointIds.Add(value))
                                    Require(false,r.TokenStartIndex,$"Duplicate light point ID {value}.");
                                if (col is >=6 and <=8) rgb|=value;
                            }
                            Require(r.Read() && r.TokenType==JsonTokenType.EndArray, r.TokenStartIndex,
                                "Each light point must have exactly ten integers.");
                            Require(rgb!=0, r.TokenStartIndex, "At least one light colour channel must be nonzero.");
                        }
                        break;
                    case "libraries":
                        Require(r.TokenType == JsonTokenType.StartObject, r.TokenStartIndex, "Expected a libraries object.");
                        HashSet<string> libraries = new(StringComparer.Ordinal);
                        while (r.Read() && r.TokenType != JsonTokenType.EndObject) {
                            var key = r.GetString()!;
                            Require(ValidLibraryName(key), r.TokenStartIndex, "Expected lib/name.glsl.");
                            Require(libraries.Add(key), r.TokenStartIndex, "Duplicate library.");
                            Require(libraries.Count<=8, r.TokenStartIndex, "Use at most eight libraries.");
                            Require(r.Read() && r.TokenType==JsonTokenType.String &&
                                r.GetString() is string content && !content.Contains('\uFEFF') && !content.Contains('\0'),
                                r.TokenStartIndex, "Expected UTF-8 library text without BOM or NUL.");
                        }
                        break;
                    default: throw Error("Unknown pipeline field.");
                }
            }
            Require(!r.Read(),r.TokenStartIndex,"Trailing pipeline data.");
            if (!fields.IsSupersetOf(["version","technique","passes","params"]))
                throw Error("Expected version, technique, passes and params.");
            return JsonNode.Parse(bytes)!.AsObject();
        }
        catch (JsonException e) {
            long start = 0;
            for (long i = 0; i < e.LineNumber && start < bytes.Length; ++i) {
                int lf = Array.IndexOf(bytes,(byte)'\n',(int)start);
                start = lf<0 ? bytes.Length : lf+1;
            }
            Require(false,Math.Min(bytes.Length,start+(e.BytePositionInLine??0)),"Invalid pipeline JSON.");
            throw;
        }
        catch (InvalidOperationException) { throw Error("Invalid pipeline value."); }
    }
}
