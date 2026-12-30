using System.IO;

namespace SlySdk.Native;

internal static class AssetFileExport
{
    // A picker filter does not restrict a typed filename. Verify before encoding.
    internal static void Write(string file, string extension, Action<Stream> encode, string wrongName)
    {
        if (!string.Equals(Path.GetExtension(file), extension, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(wrongName);
        var target = Path.GetFullPath(file);
        ProjectArchive.ValidatePath(Path.GetFileName(target));
        var existing = new FileInfo(target);
        bool replace = existing.Exists;
        var temp = Path.Combine(existing.DirectoryName!, $".sly-export-{Guid.NewGuid():N}.tmp");
        try
        {
            using (var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                encode(stream);
                if (stream.Length == 0) throw new InvalidDataException(wrongName);
                stream.Flush(flushToDisk: true);
            }
            // Never truncate the previous file if encoding fails or another file appeared.
            if (replace && (existing.Length != new FileInfo(target).Length ||
                            existing.LastWriteTimeUtc != File.GetLastWriteTimeUtc(target)))
                throw new IOException(wrongName);
            File.Move(temp, target, overwrite: replace);
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
    }
}
