using System.Globalization;
using System.IO;
using System.Text;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Keep the 2:1 panorama in its original projection. Only the final sRGB
    // pixels enter the project. Memory is bounded by a scanline and the preview.
    private static ShaderPicture DecodeRadianceSky(string file, bool nl, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        using var stream = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read, 65536, FileOptions.SequentialScan);
        if (stream.Length is < 16 or > 144 * 1024 * 1024)
            throw new InvalidDataException(nl ? "Kies een Radiance-bestand tot 144 MiB." : "Choose a Radiance file up to 144 MiB.");
        InvalidDataException Bad() => new(nl ? "Ongeldige of onvolledige Radiance RGBE-hemel (.hdr)." :
            "Invalid or incomplete Radiance RGBE sky (.hdr).");
        int Read()
        {
            int b = stream.ReadByte();
            return b >= 0 ? b : throw Bad();
        }
        string Line()
        {
            var line = new StringBuilder();
            while (stream.Position < 16384)
            {
                int b = Read();
                if (b == 10) return line.ToString().TrimEnd('\r');
                if (b == 0 || line.Length >= 4096) throw Bad();
                line.Append((char)b);
            }
            throw Bad();
        }
        if (Line() is not ("#?RADIANCE" or "#?RGBE")) throw Bad();
        bool rgbe = false;
        while (Line() is { Length: > 0 } line)
        {
            if (!line.StartsWith("FORMAT=", StringComparison.Ordinal)) continue;
            if (rgbe || line != "FORMAT=32-bit_rle_rgbe") throw Bad();
            rgbe = true;
        }
        if (!rgbe) throw Bad();
        var axes = Line().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        if (axes.Length != 4 || axes[0] is not ("-Y" or "+Y") || axes[2] is not ("+X" or "-X") ||
            !int.TryParse(axes[1], NumberStyles.None, CultureInfo.InvariantCulture, out int h) ||
            !int.TryParse(axes[3], NumberStyles.None, CultureInfo.InvariantCulture, out int w) ||
            h is < 1 or > 4096 || w != 2 * h)
            throw new InvalidDataException(nl ? "Kies een 2:1-panorama met horizontale rijen, tot 8192 × 4096." :
                "Choose a 2:1 panorama with horizontal scanlines, up to 8192 × 4096.");

        int width = GuestShaderImages.Width(GuestShaderImages.Sky), height = GuestShaderImages.Height(GuestShaderImages.Sky);
        var xs = SkyWeights(w, width, axes[2] == "-X", true);
        var ys = SkyWeights(h, height, axes[0] == "+Y", false);
        var linear = new double[width * height * 3];
        var scan = new byte[4 * w];
        var scales = new double[256];
        for (int i = 1; i < scales.Length; i++) scales[i] = Math.ScaleB(1, i - 136);
        for (int y = 0; y < h; y++)
        {
            token.ThrowIfCancellationRequested();
            int a = Read(), b = Read(), c = Read(), d = Read();
            if (w >= 8 && a == 2 && b == 2 && c < 128)
            {
                if ((c << 8 | d) != w) throw Bad();
                for (int plane = 0; plane < 4; plane++)
                {
                    for (int x = 0; x < w;)
                    {
                        int packet = Read(), length = packet > 128 ? packet - 128 : packet;
                        if (length == 0 || length > w - x) throw Bad();
                        var span = scan.AsSpan(plane * w + x, length);
                        if (packet > 128) span.Fill((byte)Read());
                        else stream.ReadExactly(span);
                        x += length;
                    }
                }
            }
            else
            {
                // Older RGBE stores interleaved pixels and optional repeats of
                // the preceding pixel. Consecutive repeat counts are low byte first.
                int shift = 0;
                for (int x = 0; x < w;)
                {
                    if (a == 1 && b == 1 && c == 1)
                    {
                        if (x == 0 || shift > 8 || (d << shift) > w - x) throw Bad();
                        int count = d << shift;
                        for (int k = 0; k < 4; k++)
                            scan.AsSpan(k * w + x, count).Fill(scan[k * w + x - 1]);
                        x += count;
                        shift += 8;
                    }
                    else
                    {
                        scan[x] = (byte)a; scan[w + x] = (byte)b;
                        scan[2 * w + x] = (byte)c; scan[3 * w + x] = (byte)d;
                        shift = 0;
                        x++;
                    }
                    if (x < w) { a = Read(); b = Read(); c = Read(); d = Read(); }
                }
            }
            // Integrate in linear light before exposure, preserving small bright sources.
            for (int x = 0; x < w; x++)
            {
                double scale = scales[scan[3 * w + x]];
                foreach (var (dy, wy) in ys[y])
                foreach (var (dx, wx) in xs[x])
                {
                    double weight = scale * wx * wy;
                    int i = 3 * (dy * width + dx);
                    linear[i] += scan[x] * weight;
                    linear[i + 1] += scan[w + x] * weight;
                    linear[i + 2] += scan[2 * w + x] * weight;
                }
            }
        }
        if (stream.Position != stream.Length) throw Bad();
        // Meter the sphere by solid angle, excluding black. Apply a single
        // Reinhard gain per pixel to keep hue and bring highlights into gamut.
        double sum = 0, area = 0;
        for (int y = 0; y < height; y++)
        {
            double weight = Math.Sin(Math.PI * (y + .5) / height);
            for (int x = 0; x < width; x++)
            {
                int i = 3 * (y * width + x);
                double luma = linear[i] * .2126 + linear[i + 1] * .7152 + linear[i + 2] * .0722;
                if (luma <= 0) continue;
                sum += weight * Math.Log(luma);
                area += weight;
            }
        }
        double exposure = area > 0 ? .18 / Math.Exp(sum / area) : 1;
        byte[] rgb = new byte[linear.Length];
        for (int i = 0; i < linear.Length; i += 3)
        {
            if (i % (3 * width) == 0) token.ThrowIfCancellationRequested();
            double peak = Math.Max(linear[i], Math.Max(linear[i + 1], linear[i + 2]));
            double gain = exposure / (1 + peak * exposure);
            for (int ch = 0; ch < 3; ch++)
            {
                double x = linear[i + ch] * gain;
                double encoded = x <= .0031308 ? 12.92 * x : 1.055 * Math.Pow(x, 1 / 2.4) - .055;
                rgb[i + ch] = (byte)Math.Clamp(Math.Round(255 * encoded), 0, 255);
            }
        }
        return new ShaderPicture(rgb, w, h);
    }

    // Area filter for downsampling. Bilinear enlargement wraps longitude only.
    private static (int Index, double Weight)[][] SkyWeights(int input, int output, bool reverse, bool wrap)
    {
        var rows = new List<(int, double)>[input];
        for (int i = 0; i < input; i++) rows[i] = new(2);
        void Add(int from, int to, double weight)
        {
            from = wrap ? (from + input) % input : Math.Clamp(from, 0, input - 1);
            rows[reverse ? input - 1 - from : from].Add((to, weight));
        }
        for (int dst = 0; dst < output; dst++)
        {
            if (input < output)
            {
                double centre = (dst + .5) * input / output - .5;
                int low = (int)Math.Floor(centre);
                Add(low, dst, 1 - (centre - low));
                Add(low + 1, dst, centre - low);
            }
            else
            {
                int start = dst * input, end = start + input;
                for (int i = start / output; i <= (end - 1) / output; i++)
                    Add(i, dst, (Math.Min(end, (i + 1) * output) - Math.Max(start, i * output)) / (double)input);
            }
        }
        return rows.Select(row => row.ToArray()).ToArray();
    }
}
