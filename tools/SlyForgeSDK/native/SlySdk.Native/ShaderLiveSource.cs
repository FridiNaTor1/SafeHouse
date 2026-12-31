using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// The opt-in shader link never reloads guest code. The built-in launcher
// module and its capabilities must still match at build time and on Apply.
internal static class ShaderLiveSource
{
    private static readonly ProjectArchive Starter = GuestShaders.Starter("Shader Studio", "SlyForge");
    private static readonly string Entry = Starter.ReadText(GuestWorkspace.CppMain).Replace("\r\n","\n");
    private static readonly JsonNode Metadata = JsonNode.Parse(Starter.ReadText(GuestWorkspace.Manifest))!;

    internal static bool Allowed(ProjectArchive? p)
    {
        if (p == null || !p.Entries.TryGetValue(GuestWorkspace.CppMain, out var cpp) ||
            cpp.Length > 4096 || p.Entries.Keys.Any(path => !GuestShaders.Source(path) && !GuestShaderImages.IsImage(path) &&
                path is not (GuestWorkspace.CppMain or GuestWorkspace.Manifest or "editor/session.json" or
                    "editor/recovery.json" or "data/NativeScene.json" or "data/NativeTexturePack.json"))) return false;
        try
        {
            GuestShaderImages.Validate(p);
            if (p.ReadText(GuestWorkspace.CppMain).Replace("\r\n","\n") != Entry) return false;
            string manifest = p.ReadText(GuestWorkspace.Manifest);
            if (ShaderStrength.Read(manifest) == null) return false;
            // Accept the project's approved intensity. Every other capability,
            // entry point, setting and permission must match the bundled sample.
            var parsed = JsonNode.Parse(manifest)!;
            parsed["settings"]!["sf_shader_strength"]!["default"] = JsonNode.Parse("1");
            return JsonNode.DeepEquals(parsed, Metadata);
        }
        catch (Exception issue) when (issue is JsonException or InvalidOperationException or
            ArgumentException or System.IO.InvalidDataException) { return false; }
    }

    internal static string Hash(string pipeline) =>
        Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(pipeline)));

    internal static bool Same(ProjectArchive first, ProjectArchive second)
    {
        // Editor session metadata is irrelevant. Check the in-memory bytes of
        // every file that can affect this launch across all asynchronous steps.
        static bool Match(ProjectArchive a, ProjectArchive b, string name) =>
            a.Entries.TryGetValue(name, out var x) ? b.Entries.TryGetValue(name, out var y)
                && x.AsSpan().SequenceEqual(y) : !b.Entries.ContainsKey(name);
        return Allowed(second) && Match(first, second, GuestWorkspace.Manifest) &&
            Match(first, second, GuestWorkspace.CppMain) && Match(first, second, GuestShaders.Pipeline) &&
            GuestShaders.Stages.All(path => Match(first, second, path)) &&
            GuestShaderImages.Paths.All(path => Match(first, second, path));
    }
}
