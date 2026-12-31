using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Neither a search term nor a source ID is ever passed to the filesystem.
// Keep the same immutable corpus for Studio and the read-only MCP tools.
internal static class StudioKnowledge
{
    private sealed record Page(string Id, string Title, string Body, string Terms = "")
    {
        internal readonly string Key = $"{Id} {Title} {Terms}";
    }

    private static readonly Lazy<Dictionary<string, Page>> Pages = new(Build);
    private const StringComparison Compare = StringComparison.OrdinalIgnoreCase;

    internal static string Search(string query, int limit = 6)
    {
        if (string.IsNullOrWhiteSpace(query)) return Read("index", limit: 500);
        string phrase = query[..Math.Min(query.Length, 256)].Trim().Trim('[', ']');
        string[] words = Regex.Matches(phrase, @"[\p{L}\d_]+(?:(?:::|[.-])[\p{L}\d_]+)*\+{0,2}")
            .Select(m => m.Value.ToLowerInvariant() switch
            {
                "nodes" or "knopen" or "knoop" => "node",
                "voertuigen" => "voertuig",
                "shaders" => "shader",
                "animations" => "animation",
                "animaties" => "animatie",
                "auto" => "voertuig",
                "drempelwaarde" => "drempel",
                "springt" => "springen",
                "boodschap" or "melding" => "bericht",
                var word => word
            })
            .Where(s => s is not ("hoe" or "ik" or "een" or "de" or "het" or "bij" or "in" or "als" or "is" or "je" or
                "wat" or "zijn" or "kan" or "wil" or "heb" or "welke" or "nodig" or "voor" or "te" or "op" or "van" or
                "met" or "die" or "en" or "mijn" or "maak" or "maken" or "how" or "to" or "the" or "a" or
                "do" or "me" or "my" or "can" or "you" or "for" or "an" or "with" or "what" or "at"))
            .Distinct().Take(12).ToArray();
        if (words.Length == 0) return Read("index", limit: 500);

        var matches = Pages.Value.Values.Where(p => p.Id != "index")
            .Select(p => (Page: p, Hit: Rank(p, phrase, words)))
            .Where(x => x.Hit.Count > 0)
            .OrderByDescending(x => x.Hit.Score)
            .ThenByDescending(x => x.Hit.Count)
            .ThenBy(x => x.Page.Id, StringComparer.Ordinal)
            .Take(Math.Clamp(limit, 1, 12)).ToArray();
        if (matches.Length == 0) return "No matching SDK sources. Read [index] for topics.";
        var result = new StringBuilder();
        foreach (var (page, hit) in matches)
        {
            if (hit.Score * 2 < matches[0].Hit.Score) break;
            // Search and Read share UTF-16 offsets into the original, unflattened text.
            int start = hit.Offset;
            int end = Boundary(page.Body, Math.Min(start + 215, page.Body.Length));
            var snippet = Regex.Replace(page.Body[start..end], @"\s+", " ").Trim();
            result.Append($"[{page.Id}] {page.Title} | offset={start}\n{snippet}");
            if (end < page.Body.Length) result.Append('…');
            result.Append('\n');
        }
        return result.ToString().TrimEnd();
    }

    private static (int Count, int Score, int Offset) Rank(Page page, string phrase, string[] words)
    {
        if (page.Id.Equals(phrase, Compare)) return (words.Length, 1000, 0);
        int score = page.Title.StartsWith(phrase + " ", Compare) || page.Id.EndsWith(":" + phrase, Compare)
            ? 100 : page.Key.Contains(phrase, Compare) ? 20 : 0;
        // Full assistant prompts often contain a precise symbol amid many ordinary
        // words. Prefer its contract over a long chapter matching incidental words.
        bool guest = page.Id.StartsWith("api:guest:", Compare);
        int firstLine = guest ? page.Body.IndexOf('\n') : -1;
        int count = 0, pos = -1, longest = 0;
        foreach (string word in words)
        {
            int title = page.Title.IndexOf(word, Compare);
            if (title >= 0)
                score += title == 0 || !char.IsLetterOrDigit(page.Title[title - 1]) || char.IsUpper(page.Title[title]) ? 12 : 7;
            else
            {
                int at = page.Body.IndexOf(word, Compare);
                if (page.Key.Contains(word, Compare)) score += 7;
                else if (at < 0) continue;
                if (at >= 0 && word.Length > longest) { pos = at; longest = word.Length; }
            }
            if (page.Id.EndsWith(":" + word, Compare) && !page.Id.EndsWith("::" + word, Compare))
                score += word.IndexOfAny(['_', '.', ':']) >= 0 ? 70 : 8;
            if (firstLine > 0 && word.Contains("::") && page.Body.AsSpan(0, firstLine).Contains(word + "(", Compare)) score += 80;
            count++;
        }
        if (count == 0) return default;
        score += count * 6;
        if (guest) score += 6;
        if (page.Id.StartsWith("api:dev:", Compare) || page.Id.StartsWith("api:cpp:", Compare)) score -= 4;
        if (page.Id.StartsWith("help:", Compare) || page.Id.StartsWith("shader:pass:", Compare)) score += 3;
        // These are packaged snapshots. Prefer current SDK entries for exact calls.
        if (page.Id is "sdk:runtime-api" or "sdk:function-index") score -= 4;
        int literal = page.Body.IndexOf(phrase, Compare);
        if (literal >= 0) { score += 5; pos = literal; }
        if (pos < 120) return (count, score, 0);
        int line = page.Body.LastIndexOf('\n', pos) + 1;
        return (count, score, Boundary(page.Body, Math.Max(line, pos - 65)));
    }

    internal static string Read(string id, int offset = 0, int limit = 6000)
    {
        if (string.IsNullOrWhiteSpace(id) || id.Length > 200 ||
            !Pages.Value.TryGetValue(id.Trim().Trim('[', ']'), out var page)) return "Unknown source ID.";
        string text = page.Body;
        int start = Boundary(text, Math.Clamp(offset, 0, text.Length));
        int end = Boundary(text, Math.Min(text.Length, start + Math.Clamp(limit, 1, 12000)));
        if (end == start && start < text.Length) end += 2; // One surrogate pair.
        string next = end < text.Length ? end.ToString() : "end";
        return $"[{page.Id}] {page.Title} | offset={start} total={text.Length} next={next}\n{text[start..end]}";
    }

    private static int Boundary(string text, int at) =>
        at > 0 && at < text.Length && char.IsLowSurrogate(text[at]) ? at - 1 : at;

    private static Dictionary<string, Page> Build()
    {
        var pages = new Dictionary<string, Page>(StringComparer.OrdinalIgnoreCase);
        foreach (var page in Headers().Concat(Manuals()).Concat(Api(pages)).Concat(Nodes()).Concat(Shaders()))
        {
            // Some PowerShell examples in the manuals use sample local drive paths.
            string body = Regex.Replace(page.Body.ReplaceLineEndings("\n"), @"\b[A-Za-z]:[\\/][^'""\r\n]*", "<local-path>");
            pages.Add(page.Id, page with { Body = body });
        }
        string contents = string.Join('\n', pages.Values.OrderBy(p => p.Id, StringComparer.Ordinal)
            .Select(p => $"[{p.Id}] {p.Title}"));
        pages.Add("index", new Page("index", "SlyForge Studio SDK",
            "Search by symbol, parameter, topic or node name in English or Dutch. Read by [id] and offset. " +
            "Use next for the following page. API entries describe contracts and required permissions. " +
            "A catalog entry does not grant capabilities to a project. C++ engine internals and SDK tools are separate from guest calls.\n" +
            "Examples: [help:sdk.nl] [help:logic.en] [sdk:animation] [api:guest:camera::setFov] [node:EnterRadius] [shader:pipeline]\n" +
            contents));
        return pages;
    }

    private static IEnumerable<Page> Manuals()
    {
        const string prefix = "SlyForge.Knowledge.";
        var assembly = typeof(StudioKnowledge).Assembly;
        foreach (string resource in assembly.GetManifestResourceNames())
        {
            if (!resource.StartsWith(prefix, StringComparison.Ordinal) || !resource.EndsWith(".md", StringComparison.Ordinal)) continue;
            string name = resource[prefix.Length..^3].ToLowerInvariant();
            int dot = name.IndexOf('.');
            string id = name[..dot] + ":" + name[(dot + 1)..];
            using var reader = new StreamReader(assembly.GetManifestResourceStream(resource)!);
            string body = reader.ReadToEnd();
            string title = Regex.Match(body, @"(?m)^# +([^\r\n]+)").Groups[1].Value;
            string terms = name.StartsWith("help.", StringComparison.Ordinal) ? "handbook handboek" : "SDK guide";
            if (id.StartsWith("help:logic.", Compare)) terms += " node";
            if (id.StartsWith("help:sdk.", Compare)) terms += " F5 playtest export";
            if (id.StartsWith("help:models.", Compare)) terms += " animatie animation GLB import Blender";
            if (id.StartsWith("help:garage.", Compare)) terms += " vehicle voertuig auto";
            if (id == "sdk:animation") terms += " animatie";
            yield return new Page(id, title, body, terms);
        }
    }

    private static IEnumerable<Page> Api(IReadOnlyDictionary<string, Page> headers)
    {
        // Create() is the global game API browser. ForMod() would read an open project.
        foreach (var (entry, nl) in GameApiCatalog.Create(true).Zip(GameApiCatalog.Create(false)))
        {
            if (entry.Area == GameApiCatalog.Language.Library) continue;
            string area = entry.Area.ToString().ToLowerInvariant();
            string name = entry.Name.Replace(' ', '-');
            string kind = entry.Area == GameApiCatalog.Language.Cpp ? "engine internal C++"
                : GameApiCatalog.DisplayLanguage(entry.Area);
            string title = $"{entry.Name} · {kind}" + (entry.Callback ? " callback" : "");
            string header = $"header:sly.{entry.SdkHeader}";
            string body = string.Join('\n', new[]
            {
                entry.Signature,
                entry.Abi.Length > 0 ? $"ABI {entry.Abi} · permission {entry.Permission}" : "",
                entry.Usage, entry.Details, entry.Example,
                entry.Alias != null ? $"Alias {entry.Alias}" : "",
                entry.Source,
                entry.SdkHeader != null && headers.ContainsKey(header) ? $"[{header}]" : "",
                nl.Usage != entry.Usage ? nl.Usage : ""
            }.Where(line => !string.IsNullOrWhiteSpace(line)));
            string terms = $"{nl.Name} {entry.Alias} {entry.Permission}";
            if (name.StartsWith("vehicle", Compare)) terms += " voertuig";
            if (name.StartsWith("animation.", Compare)) terms += " animatie";
            if (name == "animation.play") terms += " afspelen";
            yield return new Page($"api:{area}:{name}", title, body, terms);
        }
        const string vehicles = "files/vehicles.json";
        yield return new Page("api:json:vehicle-drive", "Vehicle drive · voertuiginstellingen",
            vehicles + "\n" + JsonSchemaAssistance.DescribeSchema(vehicles, true) + "\n" +
            JsonSchemaAssistance.DescribeSchema(vehicles, false));
    }

    private static IEnumerable<Page> Headers()
    {
        // Only names from the embedded SDK fingerprint list. SdkHeaders verifies each digest.
        foreach (string source in SdkHeaders.All)
        {
            string body;
            try { body = SdkHeaders.Read(source); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { continue; }
            string header = source[SdkHeaders.Prefix.Length..];
            yield return new Page("header:" + header.Replace('/', '.'), $"<{header}> · C++ SDK header", body);
        }
    }

    private static IEnumerable<Page> Nodes()
    {
        yield return new Page("nodes", "Logic Studio nodes · visuele logica",
            $"Guides [help:logic.en] [help:logic.nl] · {LogicDocument.MaxNodes} nodes, {LogicDocument.MaxWires} wires, " +
            $"{LogicDocument.MaxObjects} objects. Connect matching ports. Use one direct object target or an object wire. " +
            "All nodes must be reachable from an event. Cycles are invalid.\n" +
            string.Join('\n', Enum.GetValues<LogicKind>().GroupBy(LogicGraph.Group)
                .Select(g => $"{g.Key} · {string.Join(", ", g.Select(kind => $"[node:{kind}]"))}")));
        foreach (var kind in Enum.GetValues<LogicKind>())
        {
            var info = LogicStudioWindow.KnowledgeNode(kind);
            var node = new LogicNode { Kind = kind };
            LogicGraph.Defaults(node);
            var inputs = LogicGraph.Inputs(kind);
            string Ports(LogicPort[] ports) => ports.Length == 0 ? "—" : string.Join(", ", ports.Select(p => $"{p.Name}:{p.Type}"));
            string body = $"{info.HelpEn}\n{info.HelpNl}\nInputs {Ports(inputs)}\nOutputs {Ports(LogicGraph.Outputs(kind))}";
            foreach (var port in inputs.Where(p => p.Type == LogicType.Number))
            {
                var (min, max, unit) = LogicGraph.Limits(kind, port.Name);
                body += FormattableString.Invariant($"\n{port.Name} {min}..{max} {unit} · default {LogicGraph.Number(node, port.Name)}");
            }
            if (kind == LogicKind.Number) body += FormattableString.Invariant($"\nValue {node.Value}");
            if (kind == LogicKind.Message) body += $"\nText 1..{LogicDocument.MaxMessage} printable ASCII characters.";
            if (node.Text.Length > 0) body += $"\nText {node.Text} · 1..24 lowercase letters, digits or _, start with a letter.";
            if (LogicGraph.IsSignal(kind)) body += " Pair SendSignal and OnSignal. No double underscore.";
            yield return new Page($"node:{kind}", $"{kind} · {info.En} · {info.Nl} · {LogicGraph.Group(kind)}", body,
                $"Logic Studio {info.Terms}" + (LogicGraph.IsEvent(kind) ? " event gebeurtenis" : ""));
        }
    }

    private static IEnumerable<Page> Shaders()
    {
        using var pipeline = JsonDocument.Parse(ShaderCatalog.PipelineJson);
        var schema = pipeline.RootElement;
        yield return new Page("shader:pipeline", "Shader Studio v2 · src/pipeline.json",
            $"Defaults {schema.GetProperty("defaults")}\nResources {schema.GetProperty("resources")}\nDebug passes {schema.GetProperty("debugPasses")}");
        foreach (string section in new[] { "techniques", "passes", "params", "debug", "examples" })
        {
            string family = section switch { "passes" => "pass", "debug" => "debug", _ => section[..^1] };
            foreach (var row in schema.GetProperty(section).EnumerateArray())
            {
                string key = row.GetProperty("id").GetString()!;
                string group = row.TryGetProperty("group", out var g) ? g.GetString()! : family;
                yield return new Page($"shader:{family}:{key}", $"{key} · {row.GetProperty("en")} · {row.GetProperty("nl")} · {group}",
                    row.GetRawText(), "Shader Studio v2 pipeline");
            }
        }
        foreach (var p in ShaderCatalog.Params)
            yield return new Page($"shader:glsl:{p.Id}", $"{p.Id} · {p.En} · {p.Nl} · GLSL",
                FormattableString.Invariant($"@sf {p.Id} · {p.Min}..{p.Max} {p.Unit} · step {p.Step}\n{p.HelpEn}\n{p.HelpNl}"));
        foreach (var look in ShaderCatalog.Presets)
            yield return new Page($"shader:look:{look.Id}", $"{look.En} · {look.Nl} · GLSL preset",
                $"{look.DescriptionEn}\n{look.DescriptionNl}\n{string.Join(", ", look.Targets)}\n{look.Vertex}\n{look.Common}\n{look.Fragment}");
    }
}

// Reuse the exact localized labels, help and aliases from the node palette without creating a window.
internal partial class LogicStudioWindow
{
    internal static (string En, string Nl, string HelpEn, string HelpNl, string Terms) KnowledgeNode(LogicKind kind)
    {
        var text = NodeDescription(kind);
        return (text.English, text.Dutch, text.HelpEn, text.HelpNl, text.Terms);
    }
}
