using System.Numerics;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    // Fixed colour.glsl reference. Project input supplies only validated numbers.
    // The rank tile is generated from the same GLSL data as the game and browser.
    private static class ColourMath
    {
        internal static readonly byte[] Noise = Convert.FromBase64String(ShaderCatalog.BlueNoiseBase64);
        internal static readonly Vector2[] Axes = [Vector2.UnitX, -Vector2.UnitX, Vector2.UnitY, -Vector2.UnitY];

        // Bilinear sampling takes place in encoded SDR. Interpolate the transfer function
        // afterwards, keeping the numerous halo taps independent of a per-channel MathF.Pow.
        private const int Segments = 8192;
        private static readonly float[] Curve = Enumerable.Range(0, Segments+1).Select(i =>
        {
            float c = (float)i / Segments;
            return c <= .04045f ? c / 12.92f : MathF.Pow((c+.055f)/1.055f, 2.4f);
        }).ToArray();

        private static float Decode(float encoded)
        {
            float x = Math.Clamp(encoded, 0, 1) * Segments;
            int i = Math.Min((int)x, Segments-1);
            return Curve[i] + (Curve[i+1] - Curve[i]) * (x-i);
        }

        internal static Vector3 Decode(Vector3 c) => new(Decode(c.X), Decode(c.Y), Decode(c.Z));
        internal static float Peak(Vector3 c) => Math.Max(c.X, Math.Max(c.Y, c.Z));
    }

    private static byte[] ColourStage(Frame original, byte[] input, Dictionary<string,double> parameters,
        bool lens, float time, float strength, CancellationToken token, string? lut)
    {
        if (strength == 0) return original.Pixels;
        int w = original.Width, h = original.Height;
        var correction = lens ? null : new ColourCorrection(parameters, lut);
        var optics = lens ? new Lens(parameters, w, h, time) : null;
        bool neutral = correction?.Neutral ?? optics!.Neutral;
        if (neutral && (strength == 1 || input == original.Pixels)) return input;
        token.ThrowIfCancellationRequested();
        var sampler = new Sampler(input,w,h);
        var source = new Sampler(original);
        var output = new byte[input.Length];
        for (int y = 0, p = 0; y < h; y++)
        {
            token.ThrowIfCancellationRequested();
            for (int x = 0; x < w; x++, p += 4)
            {
                var c = sampler.Read(x,y);
                if (!neutral)
                    c = correction != null ? correction.Apply(sampler, x, y, h, c) : optics!.Apply(sampler, x, y, c);
                if (strength != 1) c = Vector3.Lerp(source.Read(x,y), c, strength);
                output[p] = Byte(c.Z);
                output[p+1] = Byte(c.Y);
                output[p+2] = Byte(c.X);
                output[p+3] = original.Pixels[p+3];
            }
        }
        return output;
    }

    private sealed class ColourCorrection
    {
        private readonly Vector3 balance;
        private readonly float lift, gamma, gain, recover, shoulder, contrast, saturation, vibrance;
        private readonly float shadows, highlights, local, sharpen, deband, dither, gamut;
        private readonly float lutMix;
        private readonly Vector3[]? table;
        private readonly int curve;
        internal bool Neutral { get; }

        internal ColourCorrection(Dictionary<string,double> values, string? lut)
        {
            float Read(string id) => (float)values[id];
            float exposure = Read("gradeExposure"), temperature = Read("gradeTemperature"), tint = Read("gradeTint");
            lift = Read("gradeLift");
            gamma = Read("gradeGamma");
            gain = Read("gradeGain");
            recover = Read("gradeRecover");
            shoulder = Read("gradeShoulder");
            contrast = Read("gradeContrast");
            saturation = Read("gradeSaturation");
            vibrance = Read("gradeVibrance");
            float curveId = Read("gradeCurve");
            curve = (int)(curveId + .5f);
            shadows = Read("gradeShadows");
            highlights = Read("gradeHighlights");
            local = Read("gradeLocal");
            sharpen = Read("gradeSharpen");
            deband = Read("gradeDeband");
            dither = Read("gradeDither");
            gamut = Read("gradeGamut");
            lutMix = Read(GuestShaderLut.MixKey);
            if (lut != null && lutMix > 0)
            {
                var bytes = Convert.FromHexString(lut);
                table = new Vector3[9*9*9];
                for (int i = 0, k = 0; i < table.Length; ++i, k += 3)
                    table[i] = new Vector3(bytes[k], bytes[k+1], bytes[k+2]) / 255f;
            }
            Neutral = table == null && exposure == 0 && temperature == 0 && tint == 0 && lift == 0 && gamma == 1 && gain == 1 &&
                recover == 0 && shoulder == 0 && contrast == 1 && saturation == 1 && vibrance == 0 && curveId == 0 &&
                shadows == 0 && highlights == 0 && local == 0 && sharpen == 0 && deband == 0 && dither == 0 && gamut == 0;
            var white = new Vector3(MathF.Pow(2, .30f*temperature + .12f*tint), MathF.Pow(2, -.12f*tint),
                MathF.Pow(2, -.32f*temperature + .12f*tint));
            balance = white * (MathF.Pow(2, exposure) / Luma(white));
        }

        // The serialized grid advances red first, then green, then blue.
        // Both lookup and interpolation operate on encoded SDR display colour.
        private static Vector3 Lookup(Vector3[] grid, Vector3 c)
        {
            var p = Vector3.Clamp(c, Vector3.Zero, Vector3.One) * 8;
            int r = Math.Min((int)p.X, 7), g = Math.Min((int)p.Y, 7), b = Math.Min((int)p.Z, 7);
            int k = (9*b+g)*9+r;
            Vector3 Red(int i) => Vector3.Lerp(grid[i], grid[i+1], p.X-r);
            Vector3 Green(int i) => Vector3.Lerp(Red(i), Red(i+9), p.Y-g);
            return Vector3.Lerp(Green(k), Green(k+81), p.Z-b);
        }

        private Vector3 Detail(in Sampler s, int x, int row, Vector3 c)
        {
            if (local == 0 && sharpen == 0 && deband == 0) return c;
            float y = Luma(c), near = 0, wide = 0, lo = y, hi = y, weight = 1;
            var clean = c;
            foreach (var d in ColourMath.Axes)
            {
                var n = s.At(x+d.X, row-d.Y);
                float light = Luma(n);
                near += light * .25f;
                lo = Math.Min(lo, light);
                hi = Math.Max(hi, light);
                if (local != 0) wide += .25f * Luma(s.At(x+d.X*3.5f, row-d.Y*3.5f));
                if (deband > 0)
                {
                    float w = 1 - Smooth(.007f,.045f,ColourMath.Peak(Vector3.Abs(c-n)));
                    clean += n * w;
                    weight += w;
                }
            }
            clean = Vector3.Lerp(c, clean / weight, deband);
            float edge = 1 - Smooth(.1f, .36f, hi-lo);
            float detail = ((y-near)*sharpen + (y-wide)*local*.48f) * edge;
            return Vector3.Clamp(clean + new Vector3(Math.Clamp(detail, lo-y, hi-y)), Vector3.Zero, Vector3.One);
        }

        private Vector3 Tone(Vector3 c)
        {
            if (curve == 0) return c;
            float y = Math.Max(Luma(c), .000001f);
            if (curve == 1) return c / (1+y);
            if (curve == 2)
            {
                float mapped = y*(y+.12f)/(y*(y+.50f)+.04f);
                return c * (mapped/y);
            }
            if (curve == 3)
            {
                var x = Vector3.Lerp(c, new Vector3(y), .09f);
                var mapped = x*(1.9f*x + new Vector3(.18f))/(x*(1.95f*x + new Vector3(.45f)) + new Vector3(.11f));
                return Vector3.Lerp(mapped, new Vector3(Luma(mapped)), .13f * Smooth(.45f,2,y));
            }
            float u = Math.Clamp((MathF.Log2(y/.18f)+9)/14.5f, 0, 1);
            float sigmoid = MathF.Pow(u*u*(3-2*u), 4.3f);
            return Vector3.Lerp(c*(sigmoid/y), new Vector3(sigmoid), .57f * Smooth(.46f,1,sigmoid));
        }

        internal Vector3 Apply(in Sampler s, int x, int row, int height, Vector3 current)
        {
            var c = ColourMath.Decode(Detail(s,x,row,current)) * balance;
            c = Vector3.Max(Vector3.Zero, c + lift*Vector3.Clamp(Vector3.One-c, Vector3.Zero, Vector3.One)) * gain;
            if (gamma != 1)
            {
                float exponent = 1 / Math.Max(.5f, gamma);
                c = new Vector3(MathF.Pow(c.X, exponent), MathF.Pow(c.Y, exponent), MathF.Pow(c.Z, exponent));
            }
            float y = Luma(c);
            c *= 1 + .75f*recover*Smooth(.001f,.02f,y)*(1-Smooth(.02f,.35f,y));
            if (contrast != 1) c *= MathF.Pow(Math.Max(Luma(c), .0001f)/.18f, contrast-1);
            float warmth = shadows + (highlights-shadows) * Smooth(.055f,.64f,Luma(c));
            c *= Vector3.One + warmth*new Vector3(.18f,-.033f,-.20f);
            c = Tone(c);
            float peak = ColourMath.Peak(c);
            if (peak > .7f && shoulder > 0)
            {
                float d = peak-.7f, compressed = .7f+d/(1+d/.30f);
                c *= 1 + (compressed/peak-1)*shoulder;
            }
            y = Luma(c);
            peak = ColourMath.Peak(c);
            float neutral = 1-Math.Clamp((peak+ColourMath.Peak(-c))/Math.Max(.05f,peak),0,1);
            c = new Vector3(y) + (c-new Vector3(y)) * (saturation*(1+vibrance*neutral*neutral));
            if (gamut > 0)
            {
                y = Math.Clamp(Luma(c),0,1);
                var delta = c-new Vector3(y);
                float limit = Math.Min((1-y)/Math.Max(.000001f,ColourMath.Peak(delta)),
                    y/Math.Max(.000001f,ColourMath.Peak(-delta)));
                c = Vector3.Lerp(c, new Vector3(y)+delta*Math.Clamp(limit,0,1), gamut);
            }
            c = EncodeRgb(c);
            if (table != null) c = Vector3.Lerp(c, Lookup(table, c), lutMix);
            if (dither > 0)
            {
                int i = ((height-1-row)&31)*32 + (x&31);
                float rank = (ColourMath.Noise[i]+.5f)/256-.5f;
                c += new Vector3(rank*dither/255);
            }
            return Vector3.Clamp(c, Vector3.Zero, Vector3.One);
        }
    }
}
