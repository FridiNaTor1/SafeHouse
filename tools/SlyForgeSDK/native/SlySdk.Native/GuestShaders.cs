using System.IO;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// The desktop editor and both portable builders use this same package contract.
// These three files are editable project sources, never C++ translation units.
internal static class GuestShaders
{
    internal const string Id = "shader-engine";
    internal const string Effect = "studio-look";
    internal const string Vertex = "src/screen.vert";
    internal const string Common = "src/common.glsl";
    internal const string Fragment = "src/post.frag";
    internal const string Pipeline = "src/pipeline.json";
    internal const int MaxFileBytes = 16 * 1024;
    internal const int MaxSectionBytes = 64 * 1024;
    internal const string Section = "slyforge.shaders.1";
    internal const string SectionV2 = "slyforge.shaders.2";
    internal static readonly string[] Stages = [Vertex, Common, Fragment];
    internal static bool Source(string? name) => name is Vertex or Common or Fragment or Pipeline;
    internal static bool Present(ProjectArchive project) => project.Entries.ContainsKey(Pipeline) ||
        Stages.Any(project.Entries.ContainsKey) || GuestShaderImages.Present(project);
    private static readonly UTF8Encoding Utf8 = new(false, true);

    internal const string PassThrough = "vec2 sfVertex(vec2 uv) { return uv; }\n";
    internal const string Helpers = """
        // Shared by the fragment stage.
        float luminance(vec3 c) {
            return dot(c, vec3(0.2126, 0.7152, 0.0722));
        }
        """;
    internal const string Lantern = """
        // Warm highlights, cool shadows. Try changing the radius or the tint.
        vec3 sfShade(vec3 rgb, vec2 uv) {
            vec2 radius = pixel * 2.5;
            vec3 glow = vec3(0.0);
            for (int i = 0; i < 6; ++i) {
                float a = float(i) * 1.04719755;
                vec3 light = sfSample(uv + radius * vec2(cos(a), sin(a)));
                glow += max(light - vec3(0.62), vec3(0.0));
            }
            vec3 tint = mix(vec3(0.76, 0.93, 1.12), vec3(1.16, 1.02, 0.86),
                            smoothstep(0.14, 0.78, luminance(rgb)));
            return rgb * tint + glow * vec3(0.19, 0.15, 0.09);
        }
        """;
    internal const string Ink = """
        // Compare neighbouring colours to find edges.
        vec3 sfShade(vec3 rgb, vec2 uv) {
            vec3 dx = sfSample(uv + vec2(pixel.x, 0.0)) - rgb;
            vec3 dy = sfSample(uv + vec2(0.0, pixel.y)) - rgb;
            float edge = smoothstep(0.07, 0.34, length(dx) + length(dy));
            vec3 print = floor(rgb * 7.0 + 0.5) / 7.0;
            return mix(print, vec3(0.018, 0.025, 0.07), edge * 0.82);
        }
        """;
    internal const string Ripple = """
        // Time is in seconds. Use pixel for a resolution-independent offset.
        vec3 sfShade(vec3 rgb, vec2 uv) {
            vec2 wave = vec2(sin(72.0 * uv.y + time * 2.5),
                             cos(44.0 * uv.x + time * 1.8));
            vec3 wet = sfSample(uv + wave * pixel * 2.2);
            return mix(rgb, wet * vec3(0.72, 1.03, 1.13), 0.76);
        }
        """;

    internal static ProjectArchive Starter(string name, string? author)
    {
        var p = ProjectArchive.Create(name, author ?? "Creator", "Select Studio Look in SafeHouse → Shaders.");
        p.Manifest["workspace"] = GuestWorkspace.Schema;
        p.Manifest["projectGuid"] = Guid.NewGuid().ToString("D");
        p.Manifest["id"] = Id;
        p.SetText(GuestWorkspace.Manifest, JsonSerializer.Serialize(new {
            id = Id, version = p.Version, runtime = GuestBehavior.Runtime(null, Id, false),
            permissions = new[] { "runtime.basic", "hud.write", "world.read" },
            settings = new {
                sf_shader_strength = new { type = "number", label = "Intensity", @default = 1, min = 0, max = 1, step = 0.05 }
            }
        }, new JsonSerializerOptions { WriteIndented = true }) + "\n");
        p.SetText(GuestWorkspace.CppMain, """
            #include <sly/sdk.h>

            // The host reads the approved shader section and applies it before the HUD.
            int sly_mod_init() {
                unsigned abi = 0;
                int result = sly::version(abi);
                if (result != SLY_OK) return result;
                if (abi != SLY_ABI_VERSION) return SLY_E_UNSUPPORTED;
                sly::log(SLY_LOG_INFO, "Shader Engine / Choose Shaders in SafeHouse or the F10 menu");
                return SLY_OK;
            }
            void sly_mod_update(float) {}
            void sly_mod_shutdown() {}
            """ + "\n");
        p.SetText(Vertex, PassThrough);
        p.SetText(Common, Helpers + "\n");
        p.SetText(Fragment, Lantern + "\n");
        return p;
    }

    internal static SortedDictionary<string,string> Read(ProjectArchive p)
    {
        GuestShaderImages.Validate(p);
        var files = new SortedDictionary<string,string>(StringComparer.Ordinal);
        if (p.Entries.Keys.Any(k => k!=Pipeline && k.Equals(Pipeline,StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException("Use the exact shader pipeline path " + Pipeline + ".");
        string[] input = p.Entries.ContainsKey(Pipeline) ? [.. Stages, Pipeline] : Stages;
        foreach (var name in input)
        {
            if (!p.Entries.TryGetValue(name, out var bytes))
                throw new InvalidDataException("Missing GLSL source: " + name);
            files.Add(name[4..], ReadStage(name, bytes));
        }
        return files;
    }

    internal static string ReadStage(string name, ReadOnlySpan<byte> bytes)
    {
        // Count the original bytes, including one optional UTF-8 signature.
        // Never trim whitespace or rewrite newlines in an editable snapshot.
        if (bytes.Length > MaxFileBytes) throw new InvalidDataException(name + ":1: 16 KiB maximum, including UTF-8 BOM.");
        string text;
        try { text = Utf8.GetString(bytes); }
        catch (DecoderFallbackException e) { throw new InvalidDataException(name + ":1: Invalid UTF-8.", e); }
        if (text.StartsWith('\uFEFF')) text = text[1..];
        if (text.StartsWith('\uFEFF')) throw new InvalidDataException(name + ":1: Repeated UTF-8 BOM.");
        if (name != Common && string.IsNullOrWhiteSpace(text))
            throw new InvalidDataException(name + ":1: Empty shader stage.");
        if (text.Contains('\0')) throw new InvalidDataException(name + ":1: Invalid null character.");
        if (name == Pipeline) _ = GuestShaderPipeline.Parse(text);
        return text;
    }

    // Same compact string representation as JSON.stringify, including literal
    // UTF-8 for supplementary characters. Even UnsafeRelaxedJsonEscaping escapes
    // surrogate pairs and some BMP characters, changing the v1 byte budget.
    private static void Quoted(StringBuilder json, string value)
    {
        json.Append('"');
        foreach (var ch in value)
        {
            switch (ch)
            {
                case '"':  json.Append("\\\""); break;
                case '\\': json.Append("\\\\"); break;
                case '\b': json.Append("\\b");  break;
                case '\f': json.Append("\\f");  break;
                case '\n': json.Append("\\n");  break;
                case '\r': json.Append("\\r");  break;
                case '\t': json.Append("\\t");  break;
                default:
                    if (ch < ' ') json.Append("\\u").Append(((int)ch).ToString("x4", System.Globalization.CultureInfo.InvariantCulture));
                    else json.Append(ch);
                    break;
            }
        }
        json.Append('"');
    }

    // The WebAssembly section length excludes its id and its own LEB, but
    // includes the LEB-encoded name length, name and complete JSON document.
    private static byte[] Payload(SortedDictionary<string,string> files, bool validateLibraries=true)
    {
        if (validateLibraries) GuestShaderLibraries.Check(files);
        var json = new StringBuilder("{\"");
        json.Append(Effect).Append("\":{");
        bool first = true;
        foreach (var (name, text) in files)
        {
            if (!first) json.Append(',');
            first = false;
            Quoted(json, name);
            json.Append(':');
            Quoted(json, text);
        }
        var data = Utf8.GetBytes(json.Append("}}").ToString());
        using var buffer = new MemoryStream();
        using var writer = new BinaryWriter(buffer, Utf8, true);
        // BinaryWriter prefixes the UTF-8 byte length as ULEB128.
        writer.Write(files.ContainsKey("pipeline.json") ? SectionV2 : Section);
        writer.Write(data);
        if (buffer.Length > MaxSectionBytes)
            throw new InvalidDataException($"Encoded shader section is {buffer.Length} bytes. Limit 64 KiB (65536 bytes) including name.");
        return buffer.ToArray();
    }

    internal static int SectionBytes(ProjectArchive p) => Payload(Read(p)).Length;

    // A draft can refer to an unfinished library. Count every encoded byte and
    // keep the same limits, without declaring the draft playable.
    internal static int DraftSectionBytes(ProjectArchive p) => Payload(Read(p),validateLibraries:false).Length;

#if SLYFORGE_DESKTOP_GLSL
    // Same x64 compiler pinned and checked by scripts/slyforge-full/stage_shaderc.py.
    internal const string CompilerHash = "8E13592EAC48B94755E4AA4C41552B210B41CA906D0BFE35B0A6D47A97D0B7C6";

    // Keep hashing and all process startup off the UI thread. Only the bound
    // Studio executable can be launched, never an executable in the project.
    internal static async Task Check(ProjectArchive p, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
        limit.CancelAfter(TimeSpan.FromSeconds(25));
        try {
            await Task.Run(() => CheckSnapshot(p, limit.Token), limit.Token).ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
        }
        catch (OperationCanceledException e) when (!token.IsCancellationRequested && limit.IsCancellationRequested) {
            throw new TimeoutException("Vulkan GLSL check timed out after 25 seconds.", e);
        }
    }

    private static FileStream OpenInstalled(string path)
    {
        if (!File.Exists(path) || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new FileNotFoundException("Install the complete Shader Studio kit. Missing or linked " + Path.GetFileName(path));
        return File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read);
    }

    private static async Task CheckSnapshot(ProjectArchive p, CancellationToken token)
    {
        var files = Read(p);
        _ = Payload(files);
        var host = SafeHouseInstallations.BundledRuntimePath;
        var folder = Path.GetDirectoryName(host)!;
        if (!Directory.Exists(folder) || (File.GetAttributes(folder) & FileAttributes.ReparsePoint) != 0)
            throw new FileNotFoundException("Install the full Studio kit to check GLSL.");
        // Keep both handles open until the child exits, so they cannot be
        // replaced between verification and LoadLibraryEx in the compiler.
        using var hostLock = OpenInstalled(host);
        using var compiler = OpenInstalled(Path.Combine(folder, "shaderc_shared.dll"));
        SafeHousePlaytest.RequireBundledRuntime(host, "WorldEditor");
        var digest = await System.Security.Cryptography.SHA256.HashDataAsync(compiler, token).ConfigureAwait(false);
        if (Convert.ToHexString(digest) != CompilerHash)
            throw new InvalidDataException("This shaderc_shared.dll does not match the Studio kit.");
        token.ThrowIfCancellationRequested();
        var temp = Directory.CreateTempSubdirectory("slyforge-glsl-");
        try {
            foreach (var (name, text) in files)
                File.WriteAllText(Path.Combine(temp.FullName, name), text, Utf8);
            GuestShaderImages.Stage(p, temp.FullName, token);
            var result = await GuestBuild.Run(host, temp.FullName, ["--editor-glsl-check"], token)
                .ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            bool pipeline = files.ContainsKey("pipeline.json");
            string marker = pipeline ? "slyforge-glsl/2" : "slyforge-glsl/1";
            if (!result.Split('\n').Any(line => line.Trim() == marker))
                throw new InvalidDataException(pipeline ? "This Studio runtime cannot check v2 pipelines."
                                                        : "This Studio runtime does not support GLSL checks.");
        }
        catch (InvalidDataException e) {
            // Runtime file names are relative to its empty private directory.
            // Prefix both the error and a possible earlier loop location.
            var message = System.Text.RegularExpressions.Regex.Replace(e.Message,
                @"(?m)^((?:screen\.vert|common\.glsl|post\.frag|pipeline\.json):[0-9]+:)", "src/$1");
            throw new InvalidDataException(message, e);
        }
        finally {
            try { temp.Delete(true); }
            catch (Exception e) when (token.IsCancellationRequested && e is IOException or UnauthorizedAccessException) { }
        }
    }
#endif

    // Only the renderer compiles GLSL. The approved WASM digest covers the exact
    // UTF-8 sources. Nothing is written to a user's live ShaderPacks directory.
    internal static byte[] Attach(ProjectArchive p, GuestLibrary.Info info, byte[] module)
    {
        if (!Present(p)) return module;
        if (p.Manifest["apiVersion"]?.GetValue<int>() != 1)
            throw new InvalidDataException("Unsupported SlyForge project API. Shader pipelines use the v1 project container.");
        if (info.Id != Id || info.Kind != "hud" || !info.Permissions.Contains("world.read"))
            throw new InvalidDataException("GLSL requires shader-engine, HUD and world.read.");
        byte[] payload = Payload(Read(p));
        using var output = new MemoryStream();
        output.Write(module);
        output.WriteByte(0); // WASM custom section
        using var writer = new BinaryWriter(output, Utf8, true);
        writer.Write7BitEncodedInt(payload.Length);
        writer.Write(payload);
        GuestShaderImages.Append(p, writer);
        if (output.Length > 8388608) throw new InvalidDataException("Guest exceeds 8 MiB.");
        return output.ToArray();
    }
}
