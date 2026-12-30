using System.Numerics;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal static partial class ShaderCaptureFile
{
    internal sealed partial class SurfaceView
    {
        // Original pre-HUD colour plus one selected point. No other lamps, specular,
        // fog, contact shadows, user code or post effects participate in this view.
        internal BitmapSource RenderDiffuse(SurfacePosition point, int radius, int red, int green, int blue,
            int power, CancellationToken token, double diffuseGain = .65, double strength = 1)
        {
            return DiffuseImage(point, radius, red, green, blue, power, token, diffuseGain, strength, out _);
        }

        private static readonly float[] LinearChannel = Enumerable.Range(0, 256).Select(value =>
        {
            float s = value / 255f;
            return s <= .04045f ? s / 12.92f : MathF.Pow((s + .055f) / 1.055f, 2.4f);
        }).ToArray();

        private static byte LitChannel(byte original, float incoming, float gain, float strength)
        {
            if (incoming == 0 || original is 0 or 255) return original;
            float basis = LinearChannel[original];
            float diffuse = incoming * basis * gain;
            float value = Math.Clamp(basis + diffuse * (1 - basis), 0, 1);
            float code = value <= .0031308f ? value * 12.92f : 1.055f * MathF.Pow(value, 1 / 2.4f) - .055f;
            // Project strength mixes encoded colours against the original sample, once.
            return (byte)Math.Clamp(original + (255 * code - original) * strength + .5f, 0, 255);
        }

        private BitmapSource DiffuseImage(SurfacePosition point, int radius, int red, int green, int blue,
            int power, CancellationToken token, double diffuseGain, double strength, out int covered)
        {
            token.ThrowIfCancellationRequested();
            ArgumentNullException.ThrowIfNull(point);
            static bool Coordinate(int n) => n is >= -1_000_000 and <= 1_000_000;
            Require(point.World == World && Coordinate(point.X) && Coordinate(point.Y) && Coordinate(point.Z),
                "point position");
            Require(radius is >= 10 and <= 1200 && power is >= 1 and <= 200 &&
                red is >= 0 and <= 255 && green is >= 0 and <= 255 && blue is >= 0 and <= 255 &&
                red + green + blue > 0, "point colour, radius or power");
            Require(diffuseGain is >= 0 and <= 2 && strength is >= 0 and <= 1, "diffuse gain or strength");
            covered = 0;
            if (diffuseGain == 0 || strength == 0) return Image;

            int width = Width, height = Height, stride = checked(width * 4);
            var pixels = new byte[checked(stride * height)];
            Image.CopyPixels(pixels, stride, 0);
            token.ThrowIfCancellationRequested();

            var lamp = new Vector3(point.X, point.Y, point.Z);
            var peak = new Vector3(LinearChannel[red], LinearChannel[green], LinearChannel[blue]) * (power * .01f);
            float radius2 = radius * radius, gain = (float)diffuseGain, mix = (float)strength;
            Vector4 Column(int i) => new(inverse[i], inverse[i + 1], inverse[i + 2], inverse[i + 3]);
            Vector4 horizontal = Column(0), vertical = Column(4), z = Column(8), offset = Column(12);
            // In the validated reversed-Z projection, the camera maps to (0,0,near,0).
            // Hence inverse column two gives its homogeneous world position.
            Require(z.W > 1e-12f, "camera origin");
            var eye = new Vector3(z.X, z.Y, z.Z) / z.W;

            int DepthCode(int pixel)
            {
                int i = pixel * 3;
                return depth[i] | depth[i + 1] << 8 | depth[i + 2] << 16;
            }

            // Match sfWorld at the centre and at the four direct neighbours. At
            // an edge only the depth fetch clamps. The projected UV still advances.
            var columns = new Vector4[width + 2];
            for (int x = -1; x <= width; x++)
                columns[x + 1] = horizontal * (2 * (x + .5f) / width - 1);

            void UnprojectRow(int y, Vector3[] destination)
            {
                token.ThrowIfCancellationRequested();
                int start = Math.Clamp(y, 0, height - 1) * width;
                Vector4 row = vertical * (1 - 2 * (y + .5f) / height);
                for (int x = -1; x <= width; x++)
                {
                    float d = DepthCode(start + Math.Clamp(x, 0, width - 1)) / 16777215f;
                    Vector4 q = columns[x + 1] + row + z * Math.Max(d, 1e-8f) + offset;
                    destination[x + 1] = new Vector3(q.X, q.Y, q.Z) / Math.Max(q.W, 1e-12f);
                }
            }

            // Keep three rows, not a second full-resolution geometry buffer. All scratch
            // data is local so a cancelled request and its replacement can run concurrently.
            var above = new Vector3[width + 2];
            var current = new Vector3[width + 2];
            var below = new Vector3[width + 2];
            UnprojectRow(-1, above);
            UnprojectRow(0, current);
            for (int y = 0; y < height; y++)
            {
                UnprojectRow(y + 1, below);
                for (int x = 1, index = y * width; x <= width; x++, index++)
                {
                    if (DepthCode(index) <= 16) continue; // sfDepth <= 1e-6
                    var p = current[x];
                    var delta = lamp - p;
                    float distance2 = delta.LengthSquared();
                    if (!(distance2 > 1e-8f && distance2 < radius2)) continue;

                    // sfNormalAt uses the shorter difference along each axis and
                    // orients its cross product towards the eye. Memory is top-down.
                    var a = current[x + 1] - p;
                    var b = p - current[x - 1];
                    var c = above[x] - p;
                    var d = p - below[x];
                    var cross = Vector3.Cross(a.LengthSquared() < b.LengthSquared() ? a : b,
                        c.LengthSquared() < d.LengthSquared() ? c : d);
                    float sign = Vector3.Dot(cross, eye - p) < 0 ? -1 : 1;
                    var normal = cross * (sign / MathF.Sqrt(Math.Max(cross.LengthSquared(), 1e-12f)));
                    if (!(normal.LengthSquared() >= .95f)) continue;
                    float cosine = Vector3.Dot(normal, delta / MathF.Sqrt(distance2));
                    if (!(cosine > 0) || !float.IsFinite(cosine)) continue;

                    // caneLocalMasked and the diffuse part of caneProcess(op=2).
                    covered++;
                    float falloff = 1 - distance2 / radius2;
                    var incoming = peak * (falloff * falloff * cosine);
                    int k = index * 4;
                    pixels[k] = LitChannel(pixels[k], incoming.Z, gain, mix);
                    pixels[k + 1] = LitChannel(pixels[k + 1], incoming.Y, gain, mix);
                    pixels[k + 2] = LitChannel(pixels[k + 2], incoming.X, gain, mix);
                }
                (above, current, below) = (current, below, above);
            }
            token.ThrowIfCancellationRequested();
            if (covered == 0) return Image;
            var result = BitmapSource.Create(width, height, Image.DpiX, Image.DpiY, PixelFormats.Bgra32, null, pixels, stride);
            result.Freeze();
            token.ThrowIfCancellationRequested();
            return result;
        }

        // Only for the two pinned, private 1280x720 Venice captures in the Studio smoke.
        // The native shader coverage image for slot 27 contains 260581 positive samples.
        internal string VerifyDiffuseFixture(CancellationToken token)
        {
            Require(World == 4 && Index == 86 && Width == 1280 && Height == 720, "diffuse fixture shape");
            var point = new SurfacePosition(4, 563, -2051, 120);
            var lit = DiffuseImage(point, 225, 255, 140, 75, 60, token, .65, .65, out int covered);
            Require(lit.IsFrozen && lit.PixelWidth == Width && lit.PixelHeight == Height &&
                lit.Format == PixelFormats.Bgra32, "diffuse output format");
            Require(ReferenceEquals(RenderDiffuse(point, 225, 255, 140, 75, 60, token, .65, 0), Image) &&
                ReferenceEquals(RenderDiffuse(point, 225, 255, 140, 75, 60, token, 0, 1), Image), "diffuse zero");
            using var stop = new CancellationTokenSource();
            stop.Cancel();
            try
            {
                RenderDiffuse(point, 225, 255, 140, 75, 60, stop.Token);
                throw new InvalidOperationException("The lamp preview ignored cancellation.");
            }
            catch (OperationCanceledException ex) when (ex.CancellationToken == stop.Token) { }

            int stride = Width * 4, changed = 0;
            var original = new byte[stride * Height];
            var result = new byte[original.Length];
            Image.CopyPixels(original, stride, 0);
            lit.CopyPixels(result, stride, 0);
            for (int i = 0; i < original.Length; i += 4)
            {
                if ((i & 65535) == 0) token.ThrowIfCancellationRequested();
                Require(result[i + 3] == original[i + 3] && result[i] >= original[i] &&
                    result[i + 1] >= original[i + 1] && result[i + 2] >= original[i + 2], "diffuse channel bounds");
                if (original[i] != result[i] || original[i + 1] != result[i + 1] || original[i + 2] != result[i + 2])
                    changed++;
            }
            void Spot(int x, int y, int r, int g, int b)
            {
                int k = y * stride + 4 * x;
                Require(Math.Abs(result[k + 2] - r) <= 1 && Math.Abs(result[k + 1] - g) <= 1 &&
                    Math.Abs(result[k] - b) <= 1, $"diffuse pixel ({x},{y})");
            }
            Spot(640, 480, 90, 96, 97);
            Spot(800, 512, 94, 94, 94);
            Spot(1080, 655, 103, 101, 83);
            Spot(953, 650, 86, 88, 74);
            Spot(720, 650, 75, 86, 87);
            Spot(1, 1, 31, 56, 54);
            string stats = $"{Backend} diffuse · positive {covered} · changed {changed} · samples 6";
            // Allow a handful of threshold/rounding ties on different CPU vector paths.
            Require(Math.Abs(covered - 260581) <= 8 && Math.Abs(changed - 168428) <= 16, stats);
            return stats;
        }
    }
}
