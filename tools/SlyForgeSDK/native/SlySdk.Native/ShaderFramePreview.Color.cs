using System.Numerics;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    private sealed record Result(ShaderLook? Look, string Stage, bool UsesTime, byte[] Pixels, BitmapSource Image,
        BitmapSource Difference, int[] Histogram)
    {
        internal string Id => Look?.Id ?? Stage;
    }

    // A look header alone cannot prove a colour reference is representative. Match all three
    // stages against the catalog with the current bindings substituted, including old examples.
    private static bool SameCode(string left, string right)
    {
        static string? Canonical(string code)
        {
            if (code.Contains("\\\n") || code.Contains("\\\r") || code.Contains('\0') ||
                code.Length > 16384 || Encoding.UTF8.GetByteCount(code) > 16384) return null;
            // Keep token boundaries ("a b" must not become "ab") and reject unterminated comments.
            var result = Regex.Replace(code.TrimStart('\uFEFF'), @"//[^\r\n]*|/\*[\s\S]*?\*/", " ");
            if (result.Contains("/*")) return null;
            return Regex.Replace(result, @"[ \t\r\n]+", " ").Trim();
        }
        return Canonical(left) is { } code && code == Canonical(right);
    }

    private static ShaderLook? Resolve(SourceText source, out Dictionary<string,double> parameters)
    {
        parameters = [];
        if (source.Intensity is < 0 or > 1 || !double.IsFinite(source.Intensity) ||
            source.Fragment.Length > 16384 || Encoding.UTF8.GetByteCount(source.Fragment) > 16384) return null;
        var id = ShaderCatalog.Identify(source.Fragment);
        var look = ShaderCatalog.Presets.FirstOrDefault(p => p.Id == id);
        if (look == null && id.Length == 0)
            look = ShaderCatalog.Presets.FirstOrDefault(p => p.Defaults.Count == 0 && SameCode(source.Fragment, p.Fragment));
        if (look == null || !SameCode(source.Vertex, look.Vertex) || !SameCode(source.Common, look.Common))
            return null;
        var expected = look.Fragment;
        var actual = source.Fragment;
        parameters = ShaderCatalog.Read(actual);
        if (parameters.Count != look.Defaults.Count) return null;
        foreach (var key in look.Defaults.Keys)
        {
            if (!parameters.TryGetValue(key, out double value) || !double.IsFinite(value)) return null;
            expected = ShaderCatalog.Set(expected, key, value);
            actual = ShaderCatalog.Set(actual, key, value);
        }
        return SameCode(actual, expected) ? look : null;
    }

    private static int LumaByte(byte[] p, int i) =>
        (2126 * p[i+2] + 7152 * p[i+1] + 722 * p[i] + 5000) / 10000;

    private static int[] CountLuma(byte[] pixels)
    {
        int[] bins = new int[64];
        for (int i = 0; i < pixels.Length; i += 4) bins[LumaByte(pixels, i) >> 2]++;
        return bins;
    }

    private static float Luma(Vector3 rgb) => Vector3.Dot(rgb, new Vector3(.2126f, .7152f, .0722f));

    private static float Smooth(float low, float high, float value)
    {
        float t = Math.Clamp((value - low) / (high - low), 0, 1);
        return t * t * (3 - 2 * t);
    }

    private readonly record struct Tap(int X, int Y, float Fx, float Fy)
    {
        internal static Tap Offset(float dx, float dy)
        {
            // sfSample uses UVs from the lower left. WPF scanlines start in the upper left.
            int ix = (int)MathF.Floor(dx), iy = (int)MathF.Floor(-dy);
            return new Tap(ix, iy, dx - ix, -dy - iy);
        }
    }

    private readonly struct Sampler(byte[] pixels, int width, int height)
    {
        internal Sampler(Frame frame) : this(frame.Pixels, frame.Width, frame.Height) { }

        internal Vector3 Read(int x, int y)
        {
            var i = (y * width + x) * 4;
            return new Vector3(pixels[i+2], pixels[i+1], pixels[i]) * (1f / 255);
        }

        internal Vector3 At(float x, float y)
        {
            x = Math.Clamp(x, 0, width - 1);
            y = Math.Clamp(y, 0, height - 1);
            int x0 = (int)x, y0 = (int)y;
            int x1 = Math.Min(x0+1, width-1), y1 = Math.Min(y0+1, height-1);
            float dx = x - x0, dy = y - y0;
            var a = Read(x0, y0);
            if (dx == 0 && dy == 0) return a;
            return Vector3.Lerp(Vector3.Lerp(a, Read(x1, y0), dx), Vector3.Lerp(Read(x0, y1), Read(x1, y1), dx), dy);
        }

        internal Vector3 Sample(int x, int y, Tap tap)
        {
            x += tap.X;
            y += tap.Y;
            int x0 = Math.Clamp(x, 0, width-1), x1 = Math.Clamp(x+1, 0, width-1);
            int y0 = Math.Clamp(y, 0, height-1), y1 = Math.Clamp(y+1, 0, height-1);
            var first = Read(x0, y0);
            if (tap.Fx == 0 && tap.Fy == 0) return first;
            return Vector3.Lerp(Vector3.Lerp(first, Read(x1, y0), tap.Fx),
                Vector3.Lerp(Read(x0, y1), Read(x1, y1), tap.Fx), tap.Fy);
        }
    }

    private static Vector3 Lantern(Sampler s, int x, int y, Vector3 rgb, Tap[] circle)
    {
        var glow = Vector3.Zero;
        foreach (var tap in circle)
            glow += Vector3.Max(s.Sample(x, y, tap) - new Vector3(.62f), Vector3.Zero);
        var tint = Vector3.Lerp(new(.76f, .93f, 1.12f), new(1.16f, 1.02f, .86f), Smooth(.14f, .78f, Luma(rgb)));
        return rgb * tint + glow * new Vector3(.19f, .15f, .09f);
    }

    private static Vector3 Ink(Sampler s, int x, int y, Vector3 rgb)
    {
        var dx = s.Sample(x, y, Tap.Offset(1, 0)) - rgb;
        var dy = s.Sample(x, y, Tap.Offset(0, 1)) - rgb;
        var edge = Smooth(.07f, .34f, dx.Length() + dy.Length());
        var q = rgb * 7 + new Vector3(.5f);
        var print = new Vector3(MathF.Floor(q.X), MathF.Floor(q.Y), MathF.Floor(q.Z)) / 7;
        return Vector3.Lerp(print, new(.018f, .025f, .07f), edge * .82f);
    }

    private static Vector3 Ripple(Sampler s, int x, int y, Vector3 rgb, int width, int height, float time)
    {
        var wave = Tap.Offset(2.2f * MathF.Sin(72 * (1 - (y + .5f) / height) + time * 2.5f),
                              2.2f * MathF.Cos(44 * ((x + .5f) / width) + time * 1.8f));
        return Vector3.Lerp(rgb, s.Sample(x, y, wave) * new Vector3(.72f, 1.03f, 1.13f), .76f);
    }

    // Mirror shaders/luna.frag on SDR code values. Offsets and weights are frame constants.
    private sealed class Grade
    {
        private readonly record struct Pair(Tap Glow, Tap Detail, float Weight);
        private readonly Pair[] ring;
        private readonly float threshold, bloom, sharpen, saturation, contrast, normalizer;
        private readonly Vector3 shadows, highlights, warmth;

        internal Grade(string id, Dictionary<string,double> parameters)
        {
            float P(string key) => (float)parameters[key];
            threshold = P("threshold");
            bloom = P("bloom");
            sharpen = P("sharpen");
            saturation = P("saturation");
            contrast = P("contrast");
            shadows = P("shadowTint") * new Vector3(-.020f, .029f, .085f);
            highlights = P("highlightWarmth") * new Vector3(.096f, .026f, -.084f);
            warmth = Vector3.One + P("highlightWarmth") * new Vector3(.31f, .015f, -.28f);
            ring = new Pair[id is "original-plus" or "performance" ? 4 : 8];
            normalizer = 2;
            for (int i = 0; i < ring.Length; i++)
            {
                var angle = i * (ring.Length == 4 ? 1.5707963268f : .7853981634f);
                var dx = MathF.Cos(angle);
                var dy = MathF.Sin(angle);
                bool near = ring.Length == 8 && i % 2 == 1;
                var radius = P("radius") * (near ? .55f : 1);
                var weight = near ? 1.5f : 1;
                ring[i] = new Pair(Tap.Offset(dx * radius, dy * radius), Tap.Offset(dx, dy), weight);
                normalizer += weight;
            }
        }

        private Vector3 Lobe(Vector3 rgb)
        {
            float y = Luma(rgb);
            const float k = .095f;
            float t = Math.Clamp(y - threshold + k, 0, 2 * k);
            float energy = Math.Max(y - threshold, t * t / (4 * k));
            return rgb * (energy / Math.Max(y, .0001f));
        }

        internal Vector3 Shade(Sampler sampler, int x, int row, Vector3 rgb)
        {
            float y = Luma(rgb), average = 0, low = y, high = y;
            var glow = 2 * Lobe(rgb);
            foreach (var tap in ring)
            {
                glow += tap.Weight * Lobe(sampler.Sample(x, row, tap.Glow));
                var p = Luma(sampler.Sample(x, row, tap.Detail));
                average += p;
                low = Math.Min(low, p);
                high = Math.Max(high, p);
            }
            glow /= normalizer;
            average /= ring.Length;
            float detail = Math.Clamp(y - average, low - y, high - y);
            float edge = 1 - Smooth(.10f, .36f, high - low);
            float ink = Smooth(.015f, .145f, y);
            var c = rgb + new Vector3(detail * sharpen * edge * ink);
            c += (1 - Smooth(.06f, .47f, y)) * shadows * ink;
            c += Smooth(.54f, .94f, y) * highlights;
            float chroma = Math.Max(c.X, Math.Max(c.Y, c.Z)) - Math.Min(c.X, Math.Min(c.Y, c.Z));
            float vibrance = 1 + (saturation - 1) * (1 - .56f * chroma);
            c = Vector3.Lerp(new Vector3(Luma(c)), c, vibrance);
            c = (c - new Vector3(.36f)) * contrast + new Vector3(.36f);
            c += glow * warmth * (bloom * (.27f + .73f * ink));
            float peak = Math.Max(c.X, Math.Max(c.Y, c.Z));
            float excess = Math.Max(peak - .84f, 0);
            float shoulder = .84f + excess / (1 + excess / .16f);
            return c * Math.Min(1, shoulder / Math.Max(peak, .0001f));
        }
    }

    private static Result? Process(SourceText source, Frame frame, float time, CancellationToken token, BufferView? view = null)
    {
        string[]? steps = view == null ? ["look"] : view.Operations;
        if (steps == null || (source.Pipeline != null && view == null) ||
            !double.IsFinite(source.Intensity) || source.Intensity is < 0 or > 1) return null;
        byte[] result = frame.Pixels;
        ShaderLook? look = null;
        bool usesTime = false;
        for (int j = 0; j < steps.Length; j++)
        {
            token.ThrowIfCancellationRequested();
            // Intermediate buffers are full-strength RGBA8. Apply the slider exactly once,
            // mixing with the original at the output pixel even after lens distortion.
            bool final = j == steps.Length-1 && (view == null || view.Buffer == "final");
            float amount = final ? (float)source.Intensity : 1;
            switch (steps[j])
            {
                case "look":
                    if (j != 0) return null;
                    look = Resolve(source, out var parameters);
                    if (look == null) return null;
                    usesTime = look.Id == "ripple";
                    result = ShadeLook(look, parameters, frame, time, amount, token);
                    break;
                case "bloom":
                    if (view == null) return null;
                    result = Composite(view.GlowBuffer ? view : view with { Buffer = "final" }, frame, result, amount, token);
                    break;
                case "grade":
                case "lens":
                    if (view == null) return null;
                    var values = view.Pipeline.Params;
                    bool lens = steps[j] == "lens";
                    usesTime |= lens && values["lensGrain"] > 0 && values["lensGrainRate"] > 0;
                    result = ColourStage(frame, result, values, lens, time, amount, token, view.Pipeline.Lut);
                    break;
                default: return null;
            }
        }
        token.ThrowIfCancellationRequested();
        int w = frame.Width, h = frame.Height;
        byte[] delta = new byte[result.Length];
        int[] histogram = new int[64];
        for (int p = 0; p < result.Length; p += 4)
        {
            if ((p & 16383) == 0) token.ThrowIfCancellationRequested();
            for (int c = p; c < p+3; c++)
                delta[c] = (byte)Math.Min(255, Math.Abs(result[c] - frame.Pixels[c]) * 4);
            delta[p+3] = result[p+3];
            histogram[LumaByte(result, p) >> 2]++;
        }
        token.ThrowIfCancellationRequested();
        var image = result == frame.Pixels ? frame.Image : Bitmap(w, h, result);
        return new Result(look, steps.LastOrDefault() ?? "scene", usesTime, result, image, Bitmap(w, h, delta), histogram);
    }

    private static byte Byte(float value) => (byte)(Math.Clamp(value, 0, 1) * 255 + .5f);

    private static byte[] ShadeLook(ShaderLook look, Dictionary<string,double> parameters, Frame frame,
        float time, float strength, CancellationToken token)
    {
        if (strength == 0 || look.Id == "bypass") return frame.Pixels;
        int w = frame.Width, h = frame.Height;
        byte[] original = frame.Pixels;
        var sampler = new Sampler(frame);
        Grade? grade = look.Id switch
        {
            "luna-notte" or "original-plus" or "performance" or "balanced" or "cinematic" or
                "world-real" or "world-real-extreme" => new Grade(look.Id, parameters),
            _ => null
        };
        Tap[] circle = look.Id == "lantern" ? Enumerable.Range(0, 6).Select(i =>
            Tap.Offset(2.5f * MathF.Cos(i * 1.04719755f), 2.5f * MathF.Sin(i * 1.04719755f))).ToArray() : [];
        token.ThrowIfCancellationRequested();
        byte[] result = new byte[original.Length];
        for (int y = 0, p = 0; y < h; y++)
        {
            token.ThrowIfCancellationRequested();
            for (int x = 0; x < w; x++, p += 4)
            {
                var rgb = new Vector3(original[p+2], original[p+1], original[p]) * (1f / 255);
                var shaded = look.Id switch
                {
                    "lantern" => Lantern(sampler, x, y, rgb, circle),
                    "ink" => Ink(sampler, x, y, rgb),
                    "ripple" => Ripple(sampler, x, y, rgb, w, h, time),
                    _ => grade?.Shade(sampler, x, y, rgb) ?? throw new InvalidOperationException()
                };
                var colour = Vector3.Lerp(rgb, Vector3.Clamp(shaded, Vector3.Zero, Vector3.One), strength);
                result[p] = Byte(colour.Z);
                result[p+1] = Byte(colour.Y);
                result[p+2] = Byte(colour.X);
                result[p+3] = original[p+3];
            }
        }
        token.ThrowIfCancellationRequested();
        return result;
    }
}
