namespace SlySdk.Native;

// Inspect saved level data without copying it, reading files from disk or sharing paths.
// This is a size and edition check. The packager still validates each payload and manifest.
internal sealed record GuestLevelBudget(int Pal, int Usa, long Bytes, int LargestObject,
    int LargestTable, bool Truncated, bool MissingEditions)
{
    internal int Count => Pal + Usa;
    internal bool TooMany => Count > GuestLevelParts.MaxCount;
    internal bool TooLarge => Bytes > GuestLevelParts.MaxTotalBytes;
    internal bool OversizedObject => LargestObject > GuestLevelParts.MaxBytes;
    internal bool OversizedTable => LargestTable > GuestLevelParts.TableBytes;
    internal bool Fits => !TooMany && !TooLarge && !OversizedObject && !OversizedTable && !Truncated;

    internal static GuestLevelBudget Read(ProjectArchive archive)
    {
        int pal = 0, usa = 0, objects = 0, tables = 0;
        long total = 0;
        bool truncated = false;
        foreach (var (key, bytes) in archive.Entries)
        {
            if (!key.StartsWith(GuestLevelParts.Root, StringComparison.Ordinal)) continue;
            var parts = key.Split('/', 5);
            if (parts.Length != 5 || parts[2] is not ("Europe" or "USA") || !GuestLevelParts.IsLevelFile(parts[4])) continue;
            if (parts[2] == "Europe") pal++;
            else usa++;
            if (GuestLevelParts.IsObjectFile(parts[4])) objects = Math.Max(objects, bytes.Length);
            else tables = Math.Max(tables, bytes.Length);
            total += bytes.Length;
            truncated |= bytes.Length < 2;
        }
        return new(pal, usa, total, objects, tables, truncated,
            pal != 0 && usa != 0 && GuestLevelParts.MissingLevels(archive).Length != 0);
    }

    internal object Report(bool pending, object? transfers = null) => new
    {
        scope = "saved_level_parts", pendingLevelEdits = pending, parts = Count, pal = Pal, usa = Usa,
        maxParts = GuestLevelParts.MaxCount, bytes = Bytes, maxBytes = GuestLevelParts.MaxTotalBytes,
        largestObjectsBytes = LargestObject, maxObjectsBytes = GuestLevelParts.MaxBytes,
        largestGroupsBytes = LargestTable, maxGroupsBytes = GuestLevelParts.TableBytes,
        withinSizeLimits = Fits, truncated = Truncated, missingRegionalLevels = MissingEditions,
        reviewableTransfers = transfers ?? Array.Empty<object>()
    };
}
