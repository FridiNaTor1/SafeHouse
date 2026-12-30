using ICSharpCode.AvalonEdit.Document;
using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ShaderPicture(byte[] Rgb, int Width, int Height);
    private const int ImageByteLimit = 32 * 1024 * 1024;
    private const int ImagePixelLimit = 32_000_000;

    private static bool ShaderImageExtension(string file) =>
        Path.GetExtension(file).ToLowerInvariant() is ".png" or ".jpg" or ".jpeg";

    // Read one bounded, immutable snapshot. The decoder sees the same bytes
    // whose dimensions were checked. No source path ends up in the project.
    private static ShaderPicture DecodeShaderImage(string path, string file, bool nl, CancellationToken token)
    {
        if (!GuestShaderImages.IsImage(path) || !ShaderImageExtension(file))
            throw new InvalidDataException(nl ? "Kies een PNG of JPEG." : "Choose a PNG or JPEG.");
        token.ThrowIfCancellationRequested();
        byte[] bytes;
        using (var stream = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            if (stream.Length is < 8 or > ImageByteLimit)
                throw new InvalidDataException(nl ? "Kies een afbeelding tot 32 MiB." : "Choose an image up to 32 MiB.");
            bytes = new byte[checked((int)stream.Length)];
            stream.ReadExactly(bytes);
        }
        token.ThrowIfCancellationRequested();
        using var probe = new MemoryStream(bytes, writable: false);
        BitmapDecoder decoder;
        if (bytes.AsSpan().StartsWith(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }))
            decoder = new PngBitmapDecoder(probe, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.None);
        else if (bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff)
            decoder = new JpegBitmapDecoder(probe, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.None);
        else throw new InvalidDataException(nl ? "Het bestand is geen PNG of JPEG." : "The file is not a PNG or JPEG.");
        var frame = decoder.Frames[0];
        int w = frame.PixelWidth, h = frame.PixelHeight;
        if (w is < 1 or > 16384 || h is < 1 or > 16384 || (long)w * h > ImagePixelLimit)
            throw new InvalidDataException(nl ? "Maximaal 32 megapixels en 16.384 pixels per zijde." :
                "Maximum 32 megapixels and 16,384 pixels per side.");

        // JPEG orientation is encoded separately from the rows of the image.
        int orientation = 1;
        if (decoder is JpegBitmapDecoder && frame.Metadata is BitmapMetadata meta &&
            meta.ContainsQuery("/app1/ifd/{ushort=274}") && meta.GetQuery("/app1/ifd/{ushort=274}") is ushort o && o <= 8)
            orientation = o;
        bool rotate = orientation >= 5;
        int targetW = GuestShaderImages.Width(path), targetH = GuestShaderImages.Height(path);
        int width = rotate ? targetH : targetW, height = rotate ? targetW : targetH;
        using var streamCopy = new MemoryStream(bytes, writable: false);
        token.ThrowIfCancellationRequested();
        var scaled = new BitmapImage();
        scaled.BeginInit();
        scaled.CacheOption = BitmapCacheOption.OnLoad;
        scaled.StreamSource = streamCopy;
        scaled.DecodePixelWidth = width;
        scaled.DecodePixelHeight = height;
        scaled.EndInit();
        if (scaled.PixelWidth != width || scaled.PixelHeight != height)
            throw new InvalidDataException(nl ? "Schalen is mislukt." : "Image scaling failed.");
        // Premultiplied sRGB over black drops alpha without exposing hidden RGB.
        var pixels = new byte[width * height * 4];
        new FormatConvertedBitmap(scaled, PixelFormats.Pbgra32, null, 0).CopyPixels(pixels, width * 4, 0);
        var rgb = new byte[targetW * targetH * 3];
        for (int y = 0; y < targetH; y++)
        {
            token.ThrowIfCancellationRequested();
            for (int x = 0; x < targetW; x++)
            {
                int sx = rotate ? y : x, sy = rotate ? x : y;
                if (orientation is 2 or 3 or 7 or 8) sx = width - 1 - sx;
                if (orientation is 3 or 4 or 6 or 7) sy = height - 1 - sy;
                int from = 4 * (sy * width + sx), to = 3 * (y * targetW + x);
                rgb[to] = pixels[from + 2];
                rgb[to + 1] = pixels[from + 1];
                rgb[to + 2] = pixels[from];
            }
        }
        return new(rgb, rotate ? h : w, rotate ? w : h);
    }

    private static BitmapSource ShaderThumbnail(string path, byte[] rgb)
    {
        int width = GuestShaderImages.Width(path);
        var picture = BitmapSource.Create(width, GuestShaderImages.Height(path), 96, 96,
            PixelFormats.Rgb24, null, rgb, width * 3);
        picture.Freeze();
        return picture;
    }

    // One operation in the same history as GLSL and the visual controls. The
    // source bytes are never edited in place, even when redoing after Save.
    private sealed class ShaderPictureEdit(MainWindow owner, ProjectArchive archive,
        string path, byte[]? before, byte[]? after) : IUndoableOperation
    {
        public void Undo() => Set(before);
        public void Redo() => Set(after);
        private void Set(byte[]? value)
        {
            if (owner.project != archive) return;
            GuestShaderImages.Set(archive, path, value);
            owner.modified = true;
            owner.ResetOverviewActivity();
            owner.ShaderSourceChanged(GuestShaders.Pipeline);
        }
    }

    private bool CanEditShaderAssets => ShaderEditing && HasPipeline(project) && shaderHistory != null &&
        !shaderSync && !playtestRunning && guestCancellation == null && shaderCheck == null;

    private void CommitShaderPicture(string path, byte[]? rgb)
    {
        if (!CanEditShaderAssets || project is not { } p || shaderHistory is not { } history)
            throw new InvalidOperationException(T("Beëindig eerst de test, build of controle.", "Finish the test, build or check first."));
        var previous = p.Entries.GetValueOrDefault(path);
        if (previous == rgb || previous != null && rgb != null && previous.AsSpan().SequenceEqual(rgb)) return;
        var draft = p.Snapshot();
        GuestShaderImages.Set(draft, path, rgb);
        GuestShaderImages.Validate(draft);
        var change = new ShaderPictureEdit(this, p, path, previous, rgb);
        change.Redo();
        history.Push(change);
    }
}
