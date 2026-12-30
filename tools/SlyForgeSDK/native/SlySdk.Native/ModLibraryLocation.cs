using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal sealed record ModLibraryLocation(string Folder, string Source);
internal sealed record ModLibraryMatch(ModLibraryLocation[] Choices, string? Folder, string? Missing);
internal sealed record ModLibrarySources(Game? Selected, IReadOnlyList<Game> Games, string? LinkedManifest,
    string? LinkedRuntime, string LocalData, string? PairedRoot = null)
{
    private static readonly StringComparer Paths = StringComparer.OrdinalIgnoreCase;

    // Mirror SafeHouse's userPaths and applySaveRoot. Extraction folders and the
    // Studio runtime are not mod libraries. Never choose by installed mod count.
    internal ModLibraryMatch Find(string region, string? manual)
    {
        var current = Selected?.Region == region ? Selected : Games.FirstOrDefault(g => g.Region == region) ?? Selected;
        var data = GuestLibrary.LibraryPath(current?.DataDirectory);
        var profiles = new Dictionary<string, string>(Paths);
        var candidates = new Dictionary<string, (string Source, int Rank, bool Exists)>(Paths);
        if (PairedRoot != null)
            profiles.Add(Path.Combine(PairedRoot, "data"), "Portable");
        else if (GuestLibrary.LibraryPath(LocalData) is { } local)
            foreach (var name in new[] { "SafeHouse", "ProjectCane" })
                profiles.TryAdd(Path.Combine(local, name), name);

        void Portable(string? path)
        {
            if (PairedRoot != null) return;
            for (int i = 0; i < 4 && path != null; i++, path = Path.GetDirectoryName(path))
                if (File.Exists(Path.Combine(path, "portable.txt")))
                {
                    profiles.TryAdd(Path.Combine(path, "data"), "Portable");
                    break;
                }
        }
        foreach (var item in Games)
        {
            Portable(GuestLibrary.LibraryPath(item.DataDirectory));
            Portable(Path.GetDirectoryName(GuestLibrary.LibraryPath(item.RuntimePath)));
        }
        Portable(data);
        var runtime = Path.GetDirectoryName(GuestLibrary.LibraryPath(current?.RuntimePath));
        Portable(runtime);
        var linked = Path.GetDirectoryName(GuestLibrary.LibraryPath(LinkedManifest));
        var linkedBin = Path.GetDirectoryName(GuestLibrary.LibraryPath(LinkedRuntime));
        Portable(linked);
        Portable(linkedBin);

        void Add(string path, string source, int rank)
        {
            bool exists = GuestLibrary.ExistingLibrary(path);
            if (!exists && rank == 0) return;
            if (!candidates.TryGetValue(path, out var old) || rank > old.Rank)
                candidates[path] = (source, rank, exists);
        }

        // SettingsPath can be the shared fallback when a portable profile has
        // never written its Settings.ini. A direct installation match wins.
        var settings = GuestLibrary.LibraryPath(current?.SettingsPath);
        var gameFolder = Path.GetDirectoryName(settings);
        if (PairedRoot == null && gameFolder != null && Paths.Equals(Path.GetFileName(gameFolder), "sly3") &&
            Paths.Equals(Path.GetFileName(settings), "Settings.ini") && File.Exists(settings))
            Add(Path.Combine(gameFolder, "Mods"), "Settings.ini", 1);

        foreach (var (profile, source) in profiles)
        {
            var owner = source == "Portable" ? Path.GetDirectoryName(profile) : null;
            bool portableRuntime = owner != null && (Paths.Equals(owner, PairedRoot) ||
                Paths.Equals(runtime, Path.Combine(owner, "bin")) ||
                (Paths.Equals(linked, data) && Paths.Equals(linkedBin, Path.Combine(owner, "bin"))));
            bool direct = data != null && Paths.Equals(Path.GetDirectoryName(data), Path.Combine(profile, "installations"));
            if (!GuestLibrary.ReadProfile(profile, out var config))
            {
                if (direct || portableRuntime)
                    candidates[profile] = (source, 4, false);
                continue;
            }
            string? Field(string key) => config.ValueKind == JsonValueKind.Object &&
                config.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.String
                    ? value.GetString() : null;
            bool associated = data != null && (Paths.Equals(GuestLibrary.LibraryPath(Field("install_dir")), Path.GetDirectoryName(data)) ||
                (config.ValueKind == JsonValueKind.Object && config.TryGetProperty("install_paths", out var paths) &&
                 paths.ValueKind == JsonValueKind.Object && paths.TryGetProperty("sly3", out var sly) &&
                 sly.ValueKind == JsonValueKind.Array && sly.EnumerateArray().Any(v => v.ValueKind == JsonValueKind.String &&
                    Paths.Equals(GuestLibrary.LibraryPath(v.GetString()), data))));
            var custom = Field("user_dir");
            var user = GuestLibrary.LibraryPath(custom);
            int rank = direct ? 4 : associated ? 3 : portableRuntime ? 2 : 0;
            if (!string.IsNullOrWhiteSpace(custom) && user == null)
            {
                if (rank != 0) candidates[profile] = (source, rank, false);
                continue;
            }
            if (user == null || !Directory.Exists(user)) user = Path.Combine(profile, "user");
            var mods = Path.Combine(user, "sly3", "Mods");
            Add(mods, source, rank);
        }
        var choices = candidates.Where(c => c.Value.Exists).OrderByDescending(c => c.Value.Rank)
            .Select(c => new ModLibraryLocation(c.Key, c.Value.Source)).ToArray();
        if (manual != null)
            return GuestLibrary.ExistingLibrary(manual)
                ? new(choices, manual, null) : new(choices, null, manual);
        if (candidates.Count == 0) return new(choices, null, null);
        int highest = candidates.Values.Max(c => c.Rank);
        var best = candidates.Where(c => c.Value.Rank == highest).ToArray();
        if (best.Length != 1) return new(choices, null, null);
        return best[0].Value.Exists ? new(choices, best[0].Key, null) : new(choices, null, best[0].Key);
    }
}

internal static partial class GuestLibrary
{
    private static bool LocationError(Exception e) => e is IOException or UnauthorizedAccessException or
        InvalidDataException or ArgumentException or NotSupportedException or System.Security.SecurityException;

    internal static string? LibraryPath(string? path)
    {
        if (string.IsNullOrWhiteSpace(path)) return null;
        try { return LocalPath(path); }
        catch (Exception e) when (LocationError(e)) { return null; }
    }

    internal static bool ExistingLibrary(string folder)
    {
        try { return Directory.Exists(Root(folder)); }
        catch (Exception e) when (LocationError(e)) { return false; }
    }

    internal static bool ReadProfile(string profile, out JsonElement config)
    {
        config = default;
        try
        {
            var path = LocalPath(Path.Combine(profile, "config", "launcher.json"));
            if (!File.Exists(path)) return true;
            using var doc = JsonDocument.Parse(ReadFile(path, MiB));
            if (doc.RootElement.ValueKind != JsonValueKind.Object) return false;
            config = doc.RootElement.Clone();
            return true;
        }
        catch (Exception e) when (LocationError(e) || e is JsonException) { return false; }
    }

    // Classic data and Lua packages belong to SafeHouse. They must not be
    // interpreted as guest modules, permission grants or playtest candidates.
    internal sealed record ClassicMod(string Id, string Name, string Version, bool Lua, bool Disabled);

    internal static (Info[] Guests, ClassicMod[] Classic) StudioInventory(string modsRoot)
    {
        var result = new List<ClassicMod>();
        var guests = List(modsRoot, (leaf, doc) =>
        {
            if (doc["format_version"]?.GetValue<int>() is not (1 or 2) ||
                doc["format"]?.ToString() != "safehouse-mod" || doc["game"]?.ToString() != "sly3") return;
            var id = doc["id"]?.ToString();
            if (id == null || !Regex.IsMatch(id, @"\A[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,63}\z") ||
                id.EndsWith(".disabled", StringComparison.OrdinalIgnoreCase) || (leaf != id && leaf != id + ".disabled")) return;
            static string Text(string? text, string fallback) =>
                string.IsNullOrWhiteSpace(text) || text.Length > 120 || text.Any(char.IsControl) ? fallback : text;
            result.Add(new(id, Text(doc["name"]?.ToString(), id), Text(doc["version"]?.ToString(), ""),
                doc["format_version"]!.GetValue<int>() == 2, leaf != id));
        });
        return (guests, result.ToArray());
    }
}
