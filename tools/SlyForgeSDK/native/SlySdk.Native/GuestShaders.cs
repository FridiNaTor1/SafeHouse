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
    internal static readonly string[] Stages = [Vertex, Common, Fragment];
    internal static bool Source(string? name) => name is Vertex or Common or Fragment;
    internal static bool Present(ProjectArchive project) => Stages.Any(project.Entries.ContainsKey);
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
        var files = new SortedDictionary<string,string>(StringComparer.Ordinal);
        foreach (var name in Stages)
        {
            if (!p.Entries.TryGetValue(name, out var bytes))
                throw new InvalidDataException("Missing GLSL source: " + name);
            if (bytes.Length > 16384) throw new InvalidDataException(name + ":1: 16 KiB maximum.");
            var text = Utf8.GetString(bytes).TrimStart('\uFEFF');
            if (name != Common && string.IsNullOrWhiteSpace(text))
                throw new InvalidDataException(name + ":1: Empty shader stage.");
            if (text.Contains('\0')) throw new InvalidDataException(name + ":1: Invalid null character.");
            files.Add(name[4..], text);
        }
        return files;
    }

#if SLYFORGE_DESKTOP_GLSL
    // Invoke the same source policy and Vulkan compiler as the bundled game.
    // Keep driver libraries out of the editor and close the helper on timeout.
    internal static async Task Check(ProjectArchive p, CancellationToken token)
    {
        var host = SafeHouseInstallations.BundledRuntimePath;
        if (!File.Exists(host)) throw new FileNotFoundException("Install the full Studio kit to check GLSL.");
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
        limit.CancelAfter(TimeSpan.FromSeconds(25));
        var temp = Directory.CreateTempSubdirectory("slyforge-glsl-");
        try {
            foreach (var (name, text) in Read(p))
                File.WriteAllText(Path.Combine(temp.FullName, name), text, Utf8);
            var result = await GuestBuild.Run(host, temp.FullName, ["--editor-glsl-check"], limit.Token)
                .ConfigureAwait(false);
            if (!result.Contains("slyforge-glsl/1", StringComparison.Ordinal))
                throw new InvalidDataException("This Studio runtime does not support GLSL checks.");
        }
        finally { temp.Delete(true); }
    }
#endif

    // Only the renderer compiles GLSL. The approved WASM digest covers the exact
    // UTF-8 sources. Nothing is written to a user's live ShaderPacks directory.
    internal static byte[] Attach(ProjectArchive p, GuestLibrary.Info info, byte[] module)
    {
        if (!Present(p)) return module;
        if (info.Id != Id || info.Kind != "hud" || !info.Permissions.Contains("world.read"))
            throw new InvalidDataException("GLSL requires shader-engine, HUD and world.read.");
        var packs = new Dictionary<string,SortedDictionary<string,string>> { [Effect] = Read(p) };
        byte[] json = JsonSerializer.SerializeToUtf8Bytes(packs, new JsonSerializerOptions {
            Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping
        });
        if (json.Length > 65536) throw new InvalidDataException("Encoded shader pack exceeds 64 KiB.");
        using var output = new MemoryStream();
        output.Write(module);
        output.WriteByte(0); // WASM custom section
        using var writer = new BinaryWriter(output, Utf8, true);
        ReadOnlySpan<byte> tag = "slyforge.shaders.1"u8;
        writer.Write7BitEncodedInt(1 + tag.Length + json.Length);
        writer.Write7BitEncodedInt(tag.Length);
        output.Write(tag);
        output.Write(json);
        if (output.Length > 8388608) throw new InvalidDataException("Guest exceeds 8 MiB.");
        return output.ToArray();
    }
}
