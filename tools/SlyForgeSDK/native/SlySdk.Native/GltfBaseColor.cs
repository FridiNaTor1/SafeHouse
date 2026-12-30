using System.IO;
using System.Text.Json;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal sealed class GltfBaseColor(JsonElement root, JsonElement views, byte[][] buffers, Func<string, byte[]>? sidecar)
{
    private const int MaxImageBytes = 32 * 1024 * 1024;
    private const long MaxImagePixels = 16_777_216;
    private readonly Dictionary<int, BitmapSource> images = [];
    private readonly Dictionary<(int Image, Color Factor, string Alpha, double Cutoff), BitmapSource> surfaces = [];
    internal sealed record Texture(BitmapSource Pixels, BitmapSource SourcePixels, TileMode Tiling);

    internal Texture? Read(JsonElement binding, Color factor, string alpha, double cutoff)
    {
        var index = binding.GetProperty("index").GetInt32();
        if (!root.TryGetProperty("textures", out var textures) || index < 0 || index >= textures.GetArrayLength()) return null;
        var texture = textures[index];
        if (!texture.TryGetProperty("source", out var source)) return null;
        int imageIndex = source.GetInt32();
        var channel = (imageIndex, factor, alpha, cutoff);
        if (!surfaces.TryGetValue(channel, out var surface))
        {
            if (!images.TryGetValue(imageIndex, out var bitmap))
            {
                bitmap = ReadImage(imageIndex);
                images[imageIndex] = bitmap;
            }
            surface = StyleImage(bitmap, factor, alpha, cutoff);
            surfaces[channel] = surface;
        }

        var wrapS = 10497;
        var wrapT = 10497;
        if (texture.TryGetProperty("sampler", out var sampler) && root.TryGetProperty("samplers", out var samplers))
        {
            var definition = samplers[sampler.GetInt32()];
            if (definition.TryGetProperty("wrapS", out var s)) wrapS = s.GetInt32();
            if (definition.TryGetProperty("wrapT", out var t)) wrapT = t.GetInt32();
        }
        var tiling = (wrapS, wrapT) switch
        {
            (33071, 33071) => TileMode.None,
            (33648, 33648) => TileMode.FlipXY,
            (33648, _) => TileMode.FlipX,
            (_, 33648) => TileMode.FlipY,
            _ => TileMode.Tile
        };
        return new Texture(surface, images[imageIndex], tiling);
    }

    private BitmapSource ReadImage(int imageIndex)
    {
        if (!root.TryGetProperty("images", out var definitions) || imageIndex < 0 || imageIndex >= definitions.GetArrayLength())
            throw new InvalidDataException("De glTF-texture verwijst naar een ontbrekende afbeelding.");
        var definition = definitions[imageIndex];
        Stream stream;
        if (definition.TryGetProperty("uri", out var value))
        {
            var uri = value.GetString() ?? throw new InvalidDataException("Ongeldige glTF-afbeeldings URI.");
            var bytes = ReadUri(uri);
            if (bytes.Length == 0 || bytes.Length > MaxImageBytes) throw new InvalidDataException("De glTF-afbeelding is leeg of groter dan 32 MB.");
            stream = new MemoryStream(bytes, writable: false);
        }
        else
        {
            var view = views[definition.GetProperty("bufferView").GetInt32()];
            var data = buffers[view.GetProperty("buffer").GetInt32()];
            int offset = view.TryGetProperty("byteOffset", out var start) ? start.GetInt32() : 0;
            var length = view.GetProperty("byteLength").GetInt32();
            if (offset < 0 || length <= 0 || length > MaxImageBytes || (long)offset + length > data.Length)
                throw new InvalidDataException("Ongeldige buffer voor glTF-afbeelding.");
            stream = new MemoryStream(data, offset, length, writable: false);
        }

        using (stream) return DecodeImage(stream);
    }

    internal static BitmapSource DecodeImage(Stream stream)
    {
        var decoder = BitmapDecoder.Create(stream, BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.None);
        if (decoder is not (PngBitmapDecoder or JpegBitmapDecoder))
            throw new InvalidDataException("Gebruik een PNG- of JPEG-texture in glTF.");
        var frame = decoder.Frames[0];
        if ((long)frame.PixelWidth * frame.PixelHeight > MaxImagePixels)
            throw new InvalidDataException("Deze texture overschrijdt 16 megapixels.");
        var bitmap = new CachedBitmap(frame, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        bitmap.Freeze();
        return bitmap;
    }

    private byte[] ReadUri(string uri)
    {
        if (!uri.StartsWith("data:", StringComparison.OrdinalIgnoreCase))
            return sidecar?.Invoke(uri) ?? throw new InvalidDataException($"Sluit texture '{uri}' in het GLB in.");
        int separator = uri.IndexOf(',');
        if (separator < 0 || !uri.AsSpan(0, separator).EndsWith(";base64", StringComparison.OrdinalIgnoreCase)
            || uri.Length - separator - 1 > (MaxImageBytes + 2) / 3 * 4)
            throw new InvalidDataException("Ongeldige ingesloten glTF-afbeelding.");
        return Convert.FromBase64String(uri[(separator + 1)..]);
    }

    internal static BitmapSource StyleImage(BitmapSource input, Color color, string alpha, double cutoff)
    {
        bool white = color.ScR == 1 && color.ScG == 1 && color.ScB == 1;
        bool noSourceAlpha = input.Format == PixelFormats.Bgr24 || input.Format == PixelFormats.Bgr32;
        if (white && (alpha == "BLEND" && color.ScA == 1 || alpha == "OPAQUE" && noSourceAlpha)) return input;
        var source = new FormatConvertedBitmap(input, PixelFormats.Bgra32, null, 0);
        int stride = source.PixelWidth * 4;
        var pixels = new byte[stride * source.PixelHeight];
        source.CopyPixels(pixels, stride, 0);
        var red = ColorLut(color.ScR);
        var green = ColorLut(color.ScG);
        var blue = ColorLut(color.ScB);
        for (int i = 0; i < pixels.Length; i += 4)
        {
            pixels[i] = blue[pixels[i]];
            pixels[i + 1] = green[pixels[i + 1]];
            pixels[i + 2] = red[pixels[i + 2]];
            var opacity = pixels[i + 3] * color.ScA;
            pixels[i + 3] = alpha switch
            {
                "MASK" => opacity >= cutoff * 255 ? (byte)255 : (byte)0,
                "BLEND" => (byte)Math.Clamp(Math.Round(opacity), 0, 255),
                _ => 255
            };
        }
        var bitmap = BitmapSource.Create(source.PixelWidth, source.PixelHeight, 96, 96, PixelFormats.Bgra32, null, pixels, stride);
        bitmap.Freeze();
        return bitmap;
    }

    private static byte[] ColorLut(float factor) => Enumerable.Range(0, 256)
        .Select(value => Color.FromScRgb(1, Color.FromRgb((byte)value, 0, 0).ScR * factor, 0, 0).R).ToArray();
}
