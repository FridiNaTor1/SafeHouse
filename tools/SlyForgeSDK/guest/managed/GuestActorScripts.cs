using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Only the generated dispatcher is replaceable. User headers remain independent
// project files, including when a link is removed or an actor is unavailable.
internal static class GuestActorScripts
{
    internal sealed record Target(string Region, int Record, int Oid, int Instance, bool Guard);
    internal sealed record Result(string Path, bool Created, bool Changed, bool Hooked);
    internal const string Dispatcher = "include/sly_actor_scripts.hpp";
    private const string Include = "#include \"sly_actor_scripts.hpp\"";
    private const string Marker = "// SlyForge actor ";
    private sealed record Link(Target Actor, bool Active);
    private sealed record Hook(string Path, string Source, bool Connected);
    private static readonly UTF8Encoding Utf8 = new(false, true);

    private static string Stem(Target actor)
    {
        if (actor.Region is not ("Europe" or "USA") || actor.Record is < 1 or > 999 ||
            actor.Oid <= 0 || actor.Instance < -1 || actor.Instance == 0)
            throw new InvalidDataException("Invalid level actor identity.");
        string region = actor.Region == "Europe" ? "pal" : "usa";
        string instance = actor.Instance == -1 ? "direct" : "i" + actor.Instance.ToString(CultureInfo.InvariantCulture);
        return FormattableString.Invariant($"actor_{region}_r{actor.Record}_o{actor.Oid}_{instance}");
    }

    internal static string PathFor(Target actor) => $"include/{Stem(actor)}.hpp";

    internal static bool IsAttached(ProjectArchive project, Target actor)
    {
        try {
            string path = PathFor(actor);
            return ReadLinks(project).Any(link => link.Active && PathFor(link.Actor) == path);
        } catch (InvalidDataException) { return false; }
    }

    internal static bool IsHooked(ProjectArchive project) =>
        project.Entries.ContainsKey(Dispatcher) && FindHook(project, insert: false)?.Connected == true;

    internal static Result Attach(ProjectArchive project, Target actor)
    {
        string path = PathFor(actor);
        if (!GuestWorkspace.IsGuest(project) || GuestBehavior.Kind(project) != null ||
            !project.Entries.ContainsKey(GuestWorkspace.CppMain) || !project.Regions.Contains(actor.Region))
            throw new InvalidDataException("Choose a standalone C++ project for this edition.");
        var links = ReadLinks(project);
        if (links.Any(link => link.Active && link.Actor.Region != actor.Region))
            throw new InvalidDataException("A level script project can target one edition at a time.");
        int index = links.FindIndex(link => PathFor(link.Actor) == path);
        var edits = new Dictionary<string, string>(StringComparer.Ordinal);
        if (index < 0) {
            if (project.Entries.Keys.Contains(path, StringComparer.OrdinalIgnoreCase))
                throw new InvalidDataException($"An unrelated source file already exists at {path}.");
            edits.Add(path, Template(actor));
            links.Add(new(actor, true));
        } else if (!links[index].Active) {
            links[index] = links[index] with { Active = true };
        }
        // Validate every planned edit before touching the in-memory project.
        string? permissions = RequestReads(project);
        if (permissions != null) edits.Add(GuestWorkspace.Manifest, permissions);
        string generated = Render(links);
        if (!IsSame(project, Dispatcher, generated)) edits.Add(Dispatcher, generated);
        var hook = FindHook(project, insert: !project.Entries.ContainsKey(Dispatcher));
        if (hook is { Connected: true } && project.ReadText(hook.Path) != hook.Source)
            edits.Add(hook.Path, hook.Source);
        if (edits.Count != 0) {
            var files = project.Entries.Keys.Concat(edits.Keys).Distinct(StringComparer.Ordinal)
                .Where(p => p == GuestWorkspace.Manifest || GuestWorkspace.Source(p) || GuestLibrary.AssetName(p));
            int count = 0, bytes = 0;
            foreach (string file in files) {
                int length = edits.TryGetValue(file, out var updated) ? Utf8.GetByteCount(updated) : project.Entries[file].Length;
                if (length <= 1024 * 1024 && ++count <= 128 && (bytes += length) <= 8 * 1024 * 1024) continue;
                throw new InvalidDataException("Adding this script exceeds the C++ project file limits.");
            }
            foreach (var (name, value) in edits) Write(project, name, value);
        }
        return new(path, index < 0, edits.Count != 0, hook?.Connected == true);
    }

    internal static bool Detach(ProjectArchive project, Target actor)
    {
        var links = ReadLinks(project);
        string path = PathFor(actor);
        int index = links.FindIndex(link => link.Active && PathFor(link.Actor) == path);
        if (index < 0) return false;
        links[index] = links[index] with { Active = false };
        Write(project, Dispatcher, Render(links));
        return true;
    }

    private static void Write(ProjectArchive project, string path, string value)
    {
        if (project.Entries.TryGetValue(path, out byte[]? bytes) && bytes.AsSpan().StartsWith(Encoding.UTF8.Preamble))
            value = "\uFEFF" + value;
        project.SetText(path, value);
    }

    private static bool IsSame(ProjectArchive project, string path, string text) =>
        project.ReadText(path).ReplaceLineEndings("\n") == text;

    // Reject foreign or manually edited generated files instead of replacing them.
    // The marker list travels with the .slyn snapshot and the loose checkout.
    private static List<Link> ReadLinks(ProjectArchive project)
    {
        var links = new List<Link>();
        if (!project.Entries.ContainsKey(Dispatcher)) {
            if (project.Entries.Keys.Contains(Dispatcher, StringComparer.OrdinalIgnoreCase))
                throw new InvalidDataException($"Resolve the file name conflict at {Dispatcher}.");
            return links;
        }
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var line in project.ReadText(Dispatcher).Split('\n')) {
            if (!line.StartsWith(Marker, StringComparison.Ordinal)) continue;
            var fields = line[Marker.Length..].TrimEnd('\r').Split(' ');
            if (fields.Length != 6 || !int.TryParse(fields[1], out int record) ||
                !int.TryParse(fields[2], out int oid) || !int.TryParse(fields[3], out int instance))
                throw new InvalidDataException($"Invalid actor link in {Dispatcher}.");
            var actor = new Target(fields[0], record, oid, instance, fields[4] == "guard");
            string path = PathFor(actor);
            if (!seen.Add(path) || !project.Entries.ContainsKey(path))
                throw new InvalidDataException($"Missing or duplicate actor script at {path}.");
            links.Add(new(actor, fields[5] == "on"));
        }
        if (links.Count == 0 || !IsSame(project, Dispatcher, Render(links)))
            throw new InvalidDataException($"Review changes in {Dispatcher}. Studio only updates its own generated file.");
        return links;
    }

    private static string Render(List<Link> links)
    {
        var text = new StringBuilder("#pragma once\n// Generated by SlyForge. Edit the individual actor headers instead.\n");
        foreach (var (actor, active) in links) {
            text.Append(Marker).Append(FormattableString.Invariant(
                $"{actor.Region} {actor.Record} {actor.Oid} {actor.Instance} {(actor.Guard ? "guard" : "object")} {(active ? "on" : "off")}\n"));
            if (active) text.Append("#include \"").Append(Stem(actor)).Append(".hpp\"\n");
        }
        text.Append("\nnamespace sly_actor_scripts {\ninline void update(float seconds) {\n    (void)seconds;\n");
        int count = links.Count(link => link.Active);
        if (count > 0) {
            // World handles are opaque. The first successful inspection identifies
            // the record for this handle, even if the actor itself is inactive.
            int budget = Math.Clamp(128 - 1 - count, 0, 4);
            text.Append($$"""
                    static sly_handle_t previous = 0;
                    static int record = 0;
                    sly_handle_t world = 0;
                    if (sly::currentWorld(world) != SLY_OK || !world) return;
                    if (previous != world) { previous = world; record = 0; }
                    unsigned logs = {{budget}};
                """).Append('\n');
        }
        foreach (var (actor, active) in links) {
            if (!active) continue;
            string key = FormattableString.Invariant($"{actor.Record}, {actor.Oid}, {actor.Instance}");
            text.Append($$"""
                    if (!record || record == {{actor.Record}}) {
                        constexpr sly::actor::Key key{ {{key}} };
                        static sly_handle_t active = 0;
                        sly::actor::State state{};
                        const int rc = sly::actor::inspect(key, state);
                        if (rc == SLY_OK) {
                            record = key.record;
                            if (state.active) {{Stem(actor)}}::update(seconds, key, state, active != world, logs);
                            active = state.active ? world : 0;
                        } else if (rc == SLY_E_STALE_HANDLE || rc == SLY_E_NOT_READY) active = 0;
                    }
                """).Append('\n');
        }
        return text.Append("}\n}\n").ToString().ReplaceLineEndings("\n");
    }

    private static string Template(Target actor)
    {
        string id = FormattableString.Invariant(
            $"{actor.Region} level {actor.Record}, OID {actor.Oid}, instance {actor.Instance}");
        string alert = actor.Guard ? """

                // Optional guard alert. Enable player.read and ai.write before using this.
                // Keep one pending command per mod and check its result on later updates.
                // static sly::command::Ticket pending = 0;
                // if (pending) {
                //     int status = SLY_E_NOT_READY;
                //     int rc = sly::command::getResult(pending, status);
                //     if (rc == SLY_E_NOT_READY) return;
                //     pending = 0;
                //     if (rc != SLY_OK || status != SLY_OK) return;
                // }
                // if (activated && state.guard) sly::actor::alert(self, 400.f, pending);
            """ : "";
        return ($$"""
            #pragma once
            #include <sly/sdk.h>
            #include <sly/actor.h>

            // {{id}}. Called each update while this placement is active.
            namespace sly_actor_scripts::{{Stem(actor)}} {
            inline void update(float seconds, const sly::actor::Key& self,
                               const sly::actor::State& state, bool activated, unsigned& logs) {
                if (activated && logs) {
                    --logs;
                    sly::log(SLY_LOG_INFO, "Actor active: {{id}}");
                }
                // Add behavior here. state.x, y and z are in cm. seconds is the elapsed time.
                (void)seconds;
                (void)self;
                (void)state;
            {{alert}}
            }
            }
            """ + "\n").ReplaceLineEndings("\n");
    }

    // Only rewrite the permissions array. Keep other settings, order and source
    // formatting intact. User approval still happens at installation.
    private static string? RequestReads(ProjectArchive project)
    {
        string original = project.ReadText(GuestWorkspace.Manifest);
        var doc = JsonNode.Parse(original)?.AsObject() ?? throw new InvalidDataException("Missing manifest.json.");
        if (!GuestLibrary.SupportsUi(doc)) throw new InvalidDataException("Actor scripts need standalone ABI 0.1.");
        var grants = GuestLibrary.ReadPermissions(doc).ToList();
        if (grants.Contains("world.read") && grants.Contains("entity.read")) return null;
        if (!grants.Contains("world.read")) grants.Insert(2, "world.read");
        if (!grants.Contains("entity.read")) grants.Insert(grants.Contains("player.read") ? 4 : 3, "entity.read");
        byte[] bytes = Utf8.GetBytes(original);
        var reader = new Utf8JsonReader(bytes);
        while (reader.Read()) {
            if (reader.TokenType != JsonTokenType.PropertyName || reader.CurrentDepth != 1 ||
                !reader.ValueTextEquals("permissions"u8)) continue;
            reader.Read();
            int start = (int)reader.TokenStartIndex;
            reader.Skip();
            string updated = Utf8.GetString(bytes, 0, start) + JsonSerializer.Serialize(grants) +
                Utf8.GetString(bytes.AsSpan((int)reader.BytesConsumed));
            if (Utf8.GetByteCount(updated) > 16384) throw new InvalidDataException("Oversized guest manifest.");
            GuestLibrary.ReadPermissions(JsonNode.Parse(updated)!.AsObject());
            return updated;
        }
        throw new InvalidDataException("Missing permissions in manifest.json.");
    }

    // Only edit one unambiguous top-level callback with a named float argument.
    // Mask comments and strings without changing offsets. Macros, raw strings
    // and unusual declarations are left for the author to connect explicitly.
    private static Hook? FindHook(ProjectArchive project, bool insert)
    {
        Hook? result = null;
        foreach (string path in project.Entries.Keys.Where(p =>
                     p.StartsWith("src/", StringComparison.Ordinal) && p.EndsWith(".cpp", StringComparison.Ordinal))) {
            string source = project.ReadText(path);
            if (!source.Contains("sly_mod_update", StringComparison.Ordinal)) continue;
            if (Regex.IsMatch(source, "\\b(?:u8|u|U|L)?R\"") || source.Contains("\\\n", StringComparison.Ordinal) ||
                source.Contains("\\\r", StringComparison.Ordinal)) return null;
            string code = Regex.Replace(source, """//[^\r\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\\r\n])*"|'(?:\\.|[^'\\\r\n])*'""",
                m => Regex.Replace(m.Value, @"[^\r\n]", " "));
            if (!Regex.IsMatch(code, @"\bsly_mod_update\b")) continue;
            var match = Regex.Match(code, @"(?m)^[ \t]*(?:extern\s+)?void\s+sly_mod_update\s*\(\s*float\s+([A-Za-z_][A-Za-z0-9_]*)\s*\)\s*\{");
            if (result != null || !match.Success || Regex.Matches(code, @"\bsly_mod_update\b").Count != 1)
                return null;
            string prefix = code[..match.Index];
            int body = match.Index + match.Length;
            string argument = match.Groups[1].Value;
            string call = $"sly_actor_scripts::update({argument});";
            bool included = Regex.Matches(source[..match.Index], """(?m)^[ \t]*(#)\s*include\s*["<]sly_actor_scripts\.hpp[">]""")
                .Any(m => code[m.Groups[1].Index] == '#');
            if (included && Regex.IsMatch(code[body..], @"^\s*sly_actor_scripts\s*::\s*update\s*\(\s*" + argument + @"\s*\)\s*;")) {
                result = new(path, source, true);
                continue;
            }
            if (!insert || prefix.Count(c => c == '{') != prefix.Count(c => c == '}') ||
                code.Contains("sly_actor_scripts", StringComparison.Ordinal) ||
                Regex.IsMatch(code, @"#(?![ \t]*include\b)")) return null;
            string eol = source.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
            string suffix = body < source.Length && source[body] is '\r' or '\n' ? "" : eol;
            string patched = source.Insert(body, eol + "    " + call + suffix);
            result = new(path, included ? patched : Include + eol + patched, true);
        }
        return result;
    }
}
