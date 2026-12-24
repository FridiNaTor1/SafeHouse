using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal static class SafeHouseModCover
{
    internal const string EntryName = "cover.png";
    private const int MaxInput = 24 * 1024 * 1024;
    private const int MaxPng = 4 * 1024 * 1024;
    private const int MaxEdge = 768;
    private const int PreviewEdge = 256;
    private static readonly byte[] PngSignature = [137, 80, 78, 71, 13, 10, 26, 10];
    private static readonly DateTimeOffset PackageDate = new(1980, 1, 1, 0, 0, 0, TimeSpan.Zero);

    internal static byte[] Import(string path)
    {
        using var file = File.OpenRead(path);
        if (file.Length is 0 or > MaxInput)
            throw new InvalidDataException("A cover must be between 1 byte and 24 MiB.");
        var source = new byte[checked((int)file.Length)];
        file.ReadExactly(source);
        return Normalize(source);
    }

    internal static byte[]? ReadFrom(ProjectArchive archive)
    {
        if (archive.Cover.Length == 0) return null;
        if (!archive.Entries.TryGetValue(archive.Cover, out var cover))
            throw new InvalidDataException("The selected cover is missing from the project.");
        return Normalize(cover);
    }

    internal static string ProjectPath(byte[] cover) =>
        $"assets/project/cover-{Convert.ToHexStringLower(SHA256.HashData(cover))}.png";

    internal static ImageSource? TryPreview(ProjectArchive archive)
    {
        if (!archive.Entries.TryGetValue(archive.Cover, out var bytes)) return null;
        try { return Preview(bytes); }
        catch (InvalidDataException) { return null; }
    }

    internal static BitmapSource Preview(byte[] cover) => Decode(cover, PreviewEdge);

    internal static void SetManifest(JsonObject manifest, byte[]? cover)
    {
        if (cover is null) manifest.Remove("cover");
        else manifest["cover"] = EntryName;
    }

    internal static void WriteEntry(ZipArchive package, byte[]? cover)
    {
        if (cover is null) return;
        if (cover.Length is 0 or > MaxPng || !cover.AsSpan().StartsWith(PngSignature))
            throw new InvalidDataException("The package cover must be a normalized PNG under 4 MiB.");
        var entry = package.CreateEntry(EntryName, CompressionLevel.NoCompression);
        entry.LastWriteTime = PackageDate;
        using var data = entry.Open();
        data.Write(cover);
    }

    private static byte[] Normalize(byte[] source)
    {
        var image = Decode(source, MaxEdge);
        var frame = BitmapFrame.Create(new FormatConvertedBitmap(image, PixelFormats.Bgra32, null, 0), null, null, null);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(frame);
        using var output = new MemoryStream();
        encoder.Save(output);
        if (output.Length > MaxPng) throw new InvalidDataException("The normalized cover exceeds 4 MiB.");
        return output.ToArray();
    }

    private static BitmapSource Decode(byte[] encoded, int maxEdge)
    {
        if (encoded.Length is 0 or > MaxInput)
            throw new InvalidDataException("A cover must be between 1 byte and 24 MiB.");
        try
        {
            using var stream = new MemoryStream(encoded, writable: false);
            var decoder = BitmapDecoder.Create(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.None);
            if (decoder is not (PngBitmapDecoder or JpegBitmapDecoder))
                throw new InvalidDataException("Select a PNG or JPEG image.");
            var image = decoder.Frames[0];
            var width = image.PixelWidth;
            var height = image.PixelHeight;
            if (width is < 1 or > 12_000 || height is < 1 or > 12_000 || (long)width * height > 50_000_000)
                throw new InvalidDataException("A cover source can have at most 50 megapixels and 12,000 pixels on either side.");
            var orientation = decoder is JpegBitmapDecoder && image.Metadata is BitmapMetadata metadata
                && metadata.GetQuery("/app1/ifd/{ushort=274}") is ushort value ? value : 1;
            stream.Position = 0;
            var bitmap = new BitmapImage();
            bitmap.BeginInit();
            bitmap.CacheOption = BitmapCacheOption.OnLoad;
            bitmap.CreateOptions = BitmapCreateOptions.PreservePixelFormat;
            bitmap.StreamSource = stream;
            if (Math.Max(width, height) > maxEdge)
            {
                if (width >= height) bitmap.DecodePixelWidth = maxEdge;
                else bitmap.DecodePixelHeight = maxEdge;
            }
            bitmap.EndInit();
            bitmap.Freeze();
            return Orient(bitmap, orientation);
        }
        catch (InvalidDataException) { throw; }
        catch (Exception issue) when (issue is IOException or NotSupportedException or ArgumentException or FormatException)
        {
            throw new InvalidDataException("The cover could not be read as a PNG or JPEG image.", issue);
        }
    }

    private static BitmapSource Orient(BitmapSource bitmap, int orientation)
    {
        var matrix = orientation switch
        {
            2 => new Matrix(-1, 0, 0, 1, 0, 0),
            3 => new Matrix(-1, 0, 0, -1, 0, 0),
            4 => new Matrix(1, 0, 0, -1, 0, 0),
            5 => new Matrix(0, 1, 1, 0, 0, 0),
            6 => new Matrix(0, 1, -1, 0, 0, 0),
            7 => new Matrix(0, -1, -1, 0, 0, 0),
            8 => new Matrix(0, -1, 1, 0, 0, 0),
            _ => Matrix.Identity
        };
        if (matrix.IsIdentity) return bitmap;
        var transformed = new TransformedBitmap(bitmap, new MatrixTransform(matrix));
        transformed.Freeze();
        return transformed;
    }
}
