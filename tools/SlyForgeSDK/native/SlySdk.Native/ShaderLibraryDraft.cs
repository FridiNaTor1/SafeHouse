using System.IO;
using System.Text;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Embedded text only. Keys never go to path, file or network APIs.
internal sealed class ShaderLibraryDraft
{
    private readonly Dictionary<string, string> stages;
    private readonly HashSet<string> signatures;
    private readonly SortedDictionary<string, string> queued = new(StringComparer.Ordinal);
    internal const string Example = "lib/glow.glsl";
    internal const string Glow = "vec3 glow(vec3 c){return c*0.9;}\n";
    private readonly string original;
    private readonly JsonObject initial, draft;
    private readonly bool bom;
    private JsonObject? Files => draft["libraries"]?.AsObject();

    internal ShaderLibraryDraft(ProjectArchive project)
    {
        stages = GuestShaders.Stages.ToDictionary(name => name, project.ReadText, StringComparer.Ordinal);
        signatures = GuestShaders.Stages.Where(name =>
            project.Entries.TryGetValue(name, out var raw) && raw.AsSpan().StartsWith(Encoding.UTF8.Preamble))
            .ToHashSet(StringComparer.Ordinal);
        original = project.ReadText(GuestShaders.Pipeline);
        bom = project.Entries[GuestShaders.Pipeline].AsSpan().StartsWith(Encoding.UTF8.Preamble);
        initial = GuestShaderPipeline.Parse(original);
        draft = (JsonObject)initial.DeepClone();
    }

    internal bool Enabled => Files != null;
    internal bool Changed => queued.Count > 0 || !JsonNode.DeepEquals(initial, draft);
    internal int Count => Files?.Count ?? 0;
    internal string[] Names => Files?.Select(pair => pair.Key).Order(StringComparer.Ordinal).ToArray() ?? [];
    internal void Enable() => draft["libraries"] ??= new JsonObject();
    internal bool CanAdd(string name) =>
        Files is { Count: < 8 } files && GuestShaderPipeline.ValidLibraryName(name) && !files.ContainsKey(name);
    internal string Read(string name) => Files![name]!.GetValue<string>();
    internal void Add(string name)
    {
        if (!CanAdd(name)) throw new InvalidDataException("Invalid or duplicate local library.");
        Files!.Add(name, "");
    }

    internal void Replace(string name, string text)
    {
        if (Files is not { } files || !files.ContainsKey(name) || !GuestShaderPipeline.ValidLibraryName(name))
            throw new InvalidDataException("Unknown local library.");
        files[name] = text;
    }

    internal void Remove(string name)
    {
        Files?.Remove(name);
        queued.Remove(name);
    }

    internal int Queued => queued.Count;
    internal string? Target(string key) => queued.GetValueOrDefault(key);
    internal bool CanInsert(string key, string stage)
    {
        if (Files?.ContainsKey(key) != true || !stages.ContainsKey(stage)) return false;
        // Be conservative for ambiguous comments. The host resolves includes
        // itself. Common and fragment share a compilation unit.
        string quoted = "\"" + key + "\"";
        return stage == GuestShaders.Vertex ? !stages[stage].Contains(quoted) :
            !stages[GuestShaders.Common].Contains(quoted) && !stages[GuestShaders.Fragment].Contains(quoted);
    }
    internal void Toggle(string key, string stage)
    {
        if (queued.Remove(key)) return;
        if (!CanInsert(key, stage)) throw new InvalidDataException("A matching include may already exist.");
        queued.Add(key, stage);
    }

    internal (string Path, string Text)[] Changes()
    {
        var changes = new List<(string, string)>();
        var graph = Encode();
        if (graph != original) changes.Add((GuestShaders.Pipeline, graph));
        foreach (var group in queued.GroupBy(pair => pair.Value))
        {
            string body = stages[group.Key];
            var ending = body.Contains("\r\n") ? "\r\n" : body.Contains('\r') ? "\r" : "\n";
            var result = string.Concat(group.Select(pair => $"#include \"{pair.Key}\"" + ending)) + body;
            if (Encoding.UTF8.GetByteCount(result) + (signatures.Contains(group.Key) ? 3 : 0) > GuestShaders.MaxFileBytes)
                throw new InvalidDataException(group.Key + " · 16 KiB UTF-8");
            changes.Add((group.Key, result));
        }
        return changes.ToArray();
    }
    internal string Encode()
    {
        if (JsonNode.DeepEquals(initial, draft)) return original;
        string text = GuestShaderPipeline.Encode(draft);
        if (new UTF8Encoding(false, true).GetByteCount(text) + (bom ? 3 : 0) > GuestShaders.MaxFileBytes)
            throw new InvalidDataException("pipeline.json · 16 KiB UTF-8");
        return text;
    }

    internal int Bytes => Encoding.UTF8.GetByteCount(JsonNode.DeepEquals(initial, draft) ? original
        : draft.ContainsKey("points") || draft.ContainsKey("lut") ? draft.ToJsonString() : draft.ToJsonString(new() { WriteIndented = true }) + "\n")
        + (bom ? 3 : 0);
}
