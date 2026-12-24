using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal sealed class SafeHouseWorldPreviewCache(string directory)
{
    private const int CacheLimit = 96;

    internal string Key(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world)
    {
        var index = Path.Combine(game.DataDirectory, "Worlds", world.Code, world.Code + ".world.json");
        var signature = string.Join('|', "world-preview-v1", game.Region, Stamp(game.ManifestPath), Stamp(game.RuntimePath),
            Stamp(index), world.Record.ToString(System.Globalization.CultureInfo.InvariantCulture), world.Code);
        return Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(signature)));
    }

    internal BitmapSource? Read(string key)
    {
        var path = Path.Combine(directory, key + ".png");
        try
        {
            if (!File.Exists(path)) return null;
            using var source = File.OpenRead(path);
            var image = BitmapFrame.Create(source, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            if (image.PixelWidth != 1200 || image.PixelHeight != 720) return null;
            image.Freeze();
            return image;
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or NotSupportedException
            or FormatException)
        {
            return null;
        }
    }

    internal void Write(string key, BitmapSource image)
    {
        var target = Path.Combine(directory, key + ".png");
        var temp = Path.Combine(directory, $"{key}.{Guid.NewGuid():N}.tmp");
        try
        {
            Directory.CreateDirectory(directory);
            using (var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(image));
                encoder.Save(stream);
            }
            File.Move(temp, target, overwrite: true);
            foreach (var old in new DirectoryInfo(directory).EnumerateFiles("*.png").OrderByDescending(file => file.LastWriteTimeUtc).Skip(CacheLimit))
                old.Delete();
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or NotSupportedException)
        {
            // Preview rendering remains available if Windows will not let us use the cache.
        }
        finally
        {
            try { File.Delete(temp); }
            catch (Exception issue) when (issue is IOException or UnauthorizedAccessException) { }
        }
    }

    private static string Stamp(string? path)
    {
        if (path is null) return "";
        var file = new FileInfo(path);
        return file.Exists ? $"{file.FullName}:{file.Length}:{file.LastWriteTimeUtc.Ticks}" : file.FullName;
    }
}
