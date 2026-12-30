using System.IO;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record StudioModule(string Key, string Function, string Nl, string En, string Source);
    private static readonly StudioModule[] StudioModules =
    [
        new(GuestShaderImages.Module(GuestShaderImages.Sky), "studioSky", "Lucht", "Sky",
            GuestShaderImages.Source(GuestShaderImages.Sky)),
        new(GuestShaderImages.Module(GuestShaderImages.Water), "studioWater", "Water", "Water",
            GuestShaderImages.Source(GuestShaderImages.Water)),
        new("lib/waves.glsl", "studioWaves", "Golven", "Waves", """
            const float waveSpeed = 1.4;
            const float waveFrequency = 58.0;
            const float waveAmplitude = 0.0025;
            vec3 studioWaves(vec3 rgb, vec2 uv) {
                float shift = sin(uv.y * waveFrequency + time * waveSpeed) * waveAmplitude;
                vec3 displaced = sfSample(uv + vec2(shift, 0.0));
                return mix(rgb, displaced, sfWaterMask(uv) * 0.35);
            }
            """ + "\n"),
        new("lib/light.glsl", "studioLight", "Licht", "Light", """
            const float spotX = 0.44;
            const float spotY = 0.38;
            const float spotRadius = 0.32;
            const float spotGain = 0.18;
            vec3 studioLight(vec3 rgb, vec2 uv) {
                float d = distance(uv, vec2(spotX, spotY));
                float glow = 1.0 - smoothstep(0.0, spotRadius, d);
                return rgb + vec3(1.0, 0.76, 0.47) * glow * spotGain;
            }
            """ + "\n"),
        new("lib/fog.glsl", "studioFog", "Mist", "Fog", """
            const float mistCentre = 0.52;
            const float mistWidth = 0.23;
            const float mistAmount = 0.18;
            vec3 studioFog(vec3 rgb, vec2 uv) {
                float density = 1.0 - smoothstep(0.0, mistWidth, abs(uv.y - mistCentre));
                return mix(rgb, vec3(0.53, 0.66, 0.80), density * mistAmount);
            }
            """ + "\n"),
        new("lib/tone.glsl", "studioTone", "Kleurtint", "Tone", """
            const float tonePivot = 0.42;
            const float toneContrast = 1.06;
            const float toneWarmth = 0.035;
            vec3 studioTone(vec3 rgb, vec2 uv) {
                vec3 colour = (rgb - tonePivot) * toneContrast + tonePivot;
                return clamp(colour + vec3(toneWarmth, 0.0, -toneWarmth), 0.0, 1.0);
            }
            """ + "\n")
    ];

    // Keep source offsets exact, including CRLF. Never insert into a comment or a
    // declaration. Ambiguous source is left untouched for explicit manual edits.
    private static readonly Regex ShaderComments = new(@"//[^\r\n]*|/\*[\s\S]*?\*/", RegexOptions.NonBacktracking);
    private static readonly Regex ShadeSignature = new(
        @"\bvec3\s+sfShade\s*\(\s*vec3\s+(?<rgb>[a-zA-Z_]\w*)\s*,\s*vec2\s+(?<uv>[a-zA-Z_]\w*)\s*\)\s*\{",
        RegexOptions.NonBacktracking);
    private static string ShaderCodeOnly(string text) => ShaderComments.Replace(text, m => new string(' ', m.Length));

    private (string Path, string Text)[] PrepareShaderModule(ProjectArchive p, StudioModule module, out string call, bool atOutput=false)
    {
        if (!HasPipeline(p)) throw new InvalidDataException(T("Open eerst een v2-project.", "Open a v2 project first."));
        var pipe = GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline));
        if (!PassIds(pipe).Contains("look"))
            throw new InvalidDataException(T("Schakel eerst de renderstap GLSL-stijl in.", "Enable the GLSL look pass first."));
        var modules = GuestShaderPipeline.Libraries(pipe);
        var code = p.ReadText(GuestShaders.Fragment);
        string visible = ShaderCodeOnly(code);
        var matches = ShadeSignature.Matches(visible);
        if (matches.Count != 1)
            throw new InvalidDataException(T("Geen eenduidige sfShade(vec3, vec2) in post.frag. Controleer je code.",
                "Expected one sfShade(vec3, vec2) in post.frag. Check the source."));
        var fn = matches[0];
        var used = new Regex(@"\b" + module.Function + @"\b", RegexOptions.NonBacktracking);
        if (modules.ContainsKey(module.Key) || GuestShaders.Stages.Select(p.ReadText).Concat(modules.Values)
            .Any(s => used.IsMatch(ShaderCodeOnly(s)) || s.Contains('"' + module.Key + '"', StringComparison.Ordinal)))
            throw new InvalidDataException(T("Deze naam is al in gebruik. Je eigen code is behouden.",
                "This name is already in use. Your code was preserved."));
        if (modules.Count >= 8) throw new InvalidDataException(T("Er is ruimte voor acht modules.", "Up to eight modules are supported."));
        var rgb = fn.Groups["rgb"].Value;
        var uv = fn.Groups["uv"].Value;
        var newline = code.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : code.Contains('\r') ? "\r" : "\n";
        call = $"{rgb} = {module.Function}({rgb}, {uv});";
        var edited = $"#include \"{module.Key}\"" + newline + (atOutput
            ? WrapShaderOutput(code, fn, module.Function, uv)
            : code.Insert(fn.Index + fn.Length, newline + "    " + call + newline));
        pipe["libraries"] ??= new JsonObject();
        pipe["libraries"]!.AsObject().Add(module.Key, module.Source);
        (string Path, string Text)[] changes =
        [
            (GuestShaders.Pipeline, GuestShaderPipeline.Encode(pipe)),
            (GuestShaders.Fragment, edited)
        ];
        var candidate = p.Snapshot();
        foreach (var (name, body) in changes)
        {
            bool bom = p.Entries[name].AsSpan().StartsWith(Encoding.UTF8.Preamble);
            candidate.SetText(name, bom ? "\uFEFF" + body : body);
        }
        // Check the whole graph and both budgets before touching either open
        // document. The runtime still performs its own GLSL check.
        _ = GuestShaders.SectionBytes(candidate);
        return changes;
    }

    private void UseStudioModule(StudioModule module, Func<string, bool>? approve = null)
    {
        if (approve != null && !IsSmokeTest()) throw new InvalidOperationException();
        if (!CanEditShaderAssets || project is not { } p)
            throw new InvalidOperationException(T("Beëindig eerst de test, build of controle.", "Finish the test, build or check first."));
        if (GuestShaderPipeline.Libraries(GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline))).ContainsKey(module.Key))
        {
            OpenShaderLibraries(module.Key);
            return;
        }
        var original = CaptureProject();
        var changes = PrepareShaderModule(p, module, out var call);
        string prompt = T("Voeg deze module toe en roep haar aan bij de start van sfShade in post.frag.",
                          "Add this module and call it at the start of sfShade in post.frag.") +
            $"\n\n#include \"{module.Key}\"\n{call}\n\n" +
            T("Je bestaande code blijft staan. Gebruik een recente v2-host. Ctrl+Z herstelt beide bestanden.",
              "Your existing code stays in place. Use a recent v2 host. Ctrl+Z restores both files.");
        bool accepted = approve?.Invoke(prompt) ?? MessageBox.Show(this, prompt, T("GLSL koppelen", "Link GLSL"),
            MessageBoxButton.OKCancel, MessageBoxImage.Question, MessageBoxResult.Cancel) == MessageBoxResult.OK;
        if (!accepted) return;
        if (!CanEditShaderAssets || project != p || !SameWorkingCopy(original, CaptureProject()))
            throw new InvalidOperationException(T("Het project is gewijzigd. Probeer opnieuw.",
                "The project changed. Try again."));
        ChangeShader(changes);
    }
}
