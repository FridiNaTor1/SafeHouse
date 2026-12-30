using System.IO;

namespace SlySdk.Native;

internal sealed partial class GuestWorkspace
{
    // One digest for each possible prefix of the publication order. The record
    // contains no destinations. Recovery never copies numbered files into src/.
    private const string SavePrefix = ".sly-save-";
    private const string SaveRecord = "/checkout.v1";
    private const string RetiredRecord = "/reviewed.v1";
    private const string PreparedArchive = "/project.ready";
    private const int RecordLimit = 12 * 1024;
    private sealed record PendingSave(string Folder, string RecordHash, string? ReadyHash);
    private PendingSave? pendingSave;
    internal bool HasInterruptedSave => pendingSave?.ReadyHash != null;

    private static string RevisionOf(Dictionary<string, string> files) =>
        Hash(Utf8.GetBytes(string.Join('\n', files.OrderBy(x => x.Key, StringComparer.Ordinal)
            .Select(x => x.Key + "\0" + x.Value))));

    private void PrepareRecovery(string folder, List<SaveItem> items, Dictionary<string, string> next)
    {
        var current = new Dictionary<string, string>(stamps, stamps.Comparer);
        var revisions = new List<string> { RevisionOf(current) };
        foreach (var item in items)
        {
            if (item.Ready == null) current.Remove(item.Name);
            else current[item.Name] = next[item.Name];
            revisions.Add(RevisionOf(current));
        }
        var record = Utf8.GetBytes(string.Join('\n', revisions));
        if (record.Length > RecordLimit) throw new InvalidDataException("Too many checkout revisions.");
        Write(Safe(folder + SaveRecord), record, false);
    }

    private IOException SaveConflict(string folder) => new(
        $"Interrupted save in {folder}. Keep the project and this folder. Review the loose files and recover a separate copy before saving.");

    private string? PendingFolder()
    {
        string? found = null;
        foreach (var entry in Directory.EnumerateFileSystemEntries(Root, SavePrefix + "*"))
        {
            var name = Path.GetFileName(entry);
            if (name.Length != SavePrefix.Length + 32 || !name.StartsWith(SavePrefix, StringComparison.OrdinalIgnoreCase) ||
                !Guid.TryParseExact(name[SavePrefix.Length..], "N", out _)) continue;
            var folder = Safe(name);
            if (!Directory.Exists(folder)) throw SaveConflict(name);
            if (!File.Exists(Safe(name + SaveRecord)))
            {
                if (File.Exists(Safe(name + RetiredRecord)) || !Directory.EnumerateFileSystemEntries(folder).Any()) continue;
                // Older builds left numbered backups without a reliable path map.
                throw SaveConflict(name);
            }
            if (found != null) throw SaveConflict(name);
            found = name;
        }
        return found;
    }

    private Mutex CheckoutMutex() => new(false, "SlyForgeSave-" + Hash(Utf8.GetBytes(FileName.ToUpperInvariant())));

    // Load also serves disk watchers and CLI inspection. It must not publish files,
    // delete backups, or treat externally edited bytes as a torn SDK write.
    private void ReadInterruptedSave(ProjectArchive project)
    {
        if (PendingFolder() is not { } folder) return;
        // An active writer owns the prepared archive. Do not open it while it is
        // replacing files, and never wait here while holding a read lock on .slyn.
        using var gate = CheckoutMutex();
        try { if (!gate.WaitOne(0)) throw new IOException("Project is being saved."); }
        catch (AbandonedMutexException) { /* Validate the interrupted transaction below. */ }
        try { ReadPreparedArchive(project, folder); }
        finally { gate.ReleaseMutex(); }
    }

    private void ReadPreparedArchive(ProjectArchive project, string folder)
    {
        var record = Read(Safe(folder + SaveRecord), RecordLimit);
        var revisions = Utf8.GetString(record).Split('\n');
        // Up to 128 writes, two optional image removals, archive and baseline.
        if (revisions.Length is < 2 or > 132 ||
            revisions.Any(text => text.Length != 64 || !text.All(char.IsAsciiHexDigitUpper)))
            throw SaveConflict(folder);

        var current = RevisionOf(stamps);
        if (current == revisions[^1])
        {
            pendingSave = new(folder, Hash(record), null);
            return; // Last replace completed. Only cleanup was interrupted.
        }
        if (!revisions.Contains(current, StringComparer.Ordinal)) throw SaveConflict(folder);

        var ready = Safe(folder + PreparedArchive);
        using var guard = File.OpenRead(ready);
        var recovered = ProjectArchive.Load(ready);
        if (!IsGuest(recovered) || recovered.Manifest["projectGuid"]?.ToString() != project.Manifest["projectGuid"]?.ToString() ||
            GuestBehavior.Kind(recovered) != GuestBehavior.Kind(project) || GuestBehavior.Extended(recovered) != GuestBehavior.Extended(project))
            throw SaveConflict(folder);
        _ = ProjectSession.Read(recovered);
        var target = Checkout(recovered).ToDictionary(pair => pair.Key, pair => Hash(pair.Value), stamps.Comparer);
        var hash = ProjectArchive.FileHash(ready);
        target.Add(Marker, stamps[Marker]);
        target.Add(Path.GetFileName(FileName), hash);
        if (RevisionOf(target) != revisions[^1] ||
            stamps.Keys.Any(key => !target.ContainsKey(key) && !GuestShaderImages.IsImage(key)))
            throw SaveConflict(folder);

        // Only a complete, validated portable snapshot becomes the working copy.
        // Leave stamps on the actual disk revision for the next explicit Save.
        project.Manifest.Clear();
        foreach (var pair in recovered.Manifest) project.Manifest.Add(pair.Key, pair.Value?.DeepClone());
        project.Entries.Clear();
        foreach (var pair in recovered.Entries) project.Entries.Add(pair.Key, pair.Value);
        pendingSave = new(folder, Hash(record), hash);
    }

    private void CheckPendingSave()
    {
        if (pendingSave is not { } prior) return;
        if (Hash(Read(Safe(prior.Folder + SaveRecord), RecordLimit)) != prior.RecordHash ||
            prior.ReadyHash != null && ProjectArchive.FileHash(Safe(prior.Folder + PreparedArchive)) != prior.ReadyHash)
            throw SaveConflict(prior.Folder);
    }

    private void RetirePendingSave()
    {
        if (pendingSave is not { } prior) return;
        CheckPendingSave();
        // Keep the entire old interrupted transaction for manual inspection.
        File.Move(Safe(prior.Folder + SaveRecord), Safe(prior.Folder + RetiredRecord));
        pendingSave = null;
    }
}
