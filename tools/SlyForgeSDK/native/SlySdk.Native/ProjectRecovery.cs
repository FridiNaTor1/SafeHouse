using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

// Each window owns one draft per active project. Its open lease also keeps another
// running editor from offering that draft. Windows releases the lease on a crash.
internal sealed class ProjectRecovery : IDisposable
{
    internal const string Entry = "editor/recovery.json";
    internal sealed record Header(int Version, string? OriginalFile, string? Revision, DateTime SavedUtc);
    internal sealed record Snapshot(ProjectArchive Archive, Header Info);
    private readonly object gate = new();
    private FileStream? lease;
    private readonly string file;

    private ProjectRecovery(string path)
    {
        file = path;
        lease = new FileStream(Path.ChangeExtension(file, ".lock"), FileMode.OpenOrCreate,
            FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
    }

    private static void CheckFolder(string folder)
    {
        Directory.CreateDirectory(folder);
        if ((File.GetAttributes(folder) & FileAttributes.ReparsePoint) != 0)
            throw new IOException("Linked recovery folder.");
    }

    internal static ProjectRecovery Start(string folder)
    {
        CheckFolder(folder);
        return new ProjectRecovery(Path.Combine(folder, Guid.NewGuid().ToString("N") + ".draft"));
    }

    internal static IEnumerable<ProjectRecovery> Pending(string folder)
    {
        if (!Directory.Exists(folder)) yield break;
        CheckFolder(folder);
        foreach (var item in new DirectoryInfo(folder).EnumerateFiles("*.draft")
            .Where(item => !item.Attributes.HasFlag(FileAttributes.ReparsePoint) &&
                Guid.TryParseExact(Path.GetFileNameWithoutExtension(item.Name), "N", out _))
            .OrderByDescending(item => item.LastWriteTimeUtc))
        {
            ProjectRecovery handle;
            try { handle = new ProjectRecovery(item.FullName); }
            catch (IOException) { continue; } // Another SDK owns it.
            if (File.Exists(item.FullName)) yield return handle;
            else handle.Dispose();
        }
    }

    internal Snapshot Read()
    {
        var archive = ProjectArchive.Load(file);
        if (!archive.Entries.Remove(Entry, out var raw) || raw.Length > 16384 ||
            JsonSerializer.Deserialize<Header>(raw) is not { Version: 1 } info ||
            info.SavedUtc.Kind != DateTimeKind.Utc ||
            (info.OriginalFile == null) != (info.Revision == null) ||
            info.OriginalFile is { } path && (!Path.IsPathFullyQualified(path) ||
                path.StartsWith(@"\\") || Path.GetFullPath(path) != path ||
                !path.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase) ||
                info.Revision is not { Length: 64 } hash || !hash.All(Uri.IsHexDigit)) ||
            ProjectSession.Read(archive).NeedsMigration)
            throw new InvalidDataException("Invalid SlyForge recovery metadata.");
        return new(archive, info);
    }

    // Only the final publish needs the lock. Leaving a project cancels publication
    // without waiting on the UI thread for a large ZIP to finish compressing.
    internal void Write(ProjectArchive snapshot, string? originalFile, string? revision)
    {
        var staging = file + "." + Guid.NewGuid().ToString("N") + ".pending";
        try
        {
            // A draft must never trigger automatic access to a network share.
            // Keep its contents recoverable as a new project instead.
            if (originalFile != null && (originalFile.StartsWith(@"\\") || !Path.IsPathFullyQualified(originalFile)))
            {
                originalFile = null;
                revision = null;
            }
            snapshot.SetText(Entry, JsonSerializer.Serialize(new Header(1, originalFile, revision, DateTime.UtcNow)));
            snapshot.Save(staging);
            lock (gate)
            {
                if (lease != null) File.Move(staging, file, overwrite: true);
            }
        }
        finally { File.Delete(staging); }
    }

    internal void Discard()
    {
        lock (gate)
        {
            if (lease == null) return;
            try { File.Delete(file); }
            finally { Dispose(); }
        }
    }

    public void Dispose()
    {
        lock (gate)
        {
            lease?.Dispose();
            lease = null;
        }
    }
}
