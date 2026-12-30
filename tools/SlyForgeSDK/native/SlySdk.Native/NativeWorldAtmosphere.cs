using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

// Keep atmosphere separate from native object patches. Classic mods map it by
// world record. Guest tests only stage the matching file in their private profile.
internal static partial class SafeHouseNativeWorldProject
{
    private const string AtmosphereRoot = "editor/native-atmosphere/";
    internal const int AtmosphereLimit = GuestAtmosphere.AtmosphereLimit;
    private static string AtmosphereName(World world) => FormattableString.Invariant($"{world.Record}.json");
    internal static string AtmosphereKey(string region, World world) => AtmosphereRoot + region + "/" + AtmosphereName(world);
    private static string AtmosphereKey(Game game, World world) => AtmosphereKey(game.Region,world);

    // The v1 overlay has one neutral files/levels/<record>/atmosphere.json.
    // SHA-256 over sorted UTF-8 "record:code\n" for the playable records of
    // SCES-53409 and SCUS-97464. No world binaries or object IDs are shared.
    internal const string SharedWorldDigest = "C20B8C61C36825F223EF7704708336BF1CF78ABECC9E3D5499BFB3D6F5B88FC7";

    private static bool KnownWorlds(Game game)
    {
        if (game.Region is not ("Europe" or "USA") || game.Worlds.Count is < 38 or > 40 ||
            game.Worlds.Select(w => w.Record).Distinct().Count() != game.Worlds.Count ||
            game.Worlds.Any(w => w.Record is < 0 or >= 40 || w.Record == 0 && w.Code != "dvd_menu" ||
                w.Record == 1 && w.Code != "sampler_menu" || string.IsNullOrEmpty(w.Code) || w.Code.Length > 64 ||
                w.Code.Any(c => !char.IsAsciiLetterOrDigit(c) && c != '_'))) return false;
        var rows = game.Worlds.Where(w => w.Record >= 2).OrderBy(w => w.Record)
            .Select(w => FormattableString.Invariant($"{w.Record}:{w.Code}\n"));
        return Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(string.Concat(rows)))) == SharedWorldDigest;
    }

    // Only call on a validated v1 profile. A manual water plane is unbound.
    // Detected basins and references to extracted objects belong to one disc.
    internal static bool IndependentAtmosphere(int record, byte[] bytes)
    {
        if (record is < 2 or >= 40) return false;
        using var document = JsonDocument.Parse(bytes);
        var profile = document.RootElement;
        return (!profile.TryGetProperty("waterOid", out var oid) || oid.GetInt32() == 0) &&
            (!profile.TryGetProperty("waterGroup", out var group) || group.GetInt32() == -1) &&
            (!profile.TryGetProperty("waterAreas", out var areas) || areas.GetArrayLength() == 0);
    }

    internal static bool CanShareAtmosphere(Game game, JsonObject manifest,
        IReadOnlyDictionary<string, byte[]>? files, IReadOnlyList<Game>? installed = null)
    {
        if (files == null || manifest["regions"] is not JsonArray { Count: 2 } regions ||
            !regions.Select(r => r?.ToString()).Order(StringComparer.Ordinal).SequenceEqual(["Europe", "USA"]) ||
            !KnownWorlds(game) || installed?.Any(g => !KnownWorlds(g)) == true ||
            files.Keys.Any(k => k.StartsWith(Root, StringComparison.OrdinalIgnoreCase) ||
                k.StartsWith(PrefabRoot, StringComparison.OrdinalIgnoreCase))) return false;

        // A second authored set must match the first in full. Never drop or
        // overwrite another edition's profile to make the package portable.
        var other = game.Region == "Europe" ? "USA" : "Europe";
        int active = 0, paired = 0;
        foreach (var world in game.Worlds)
        {
            if (!files.TryGetValue(AtmosphereKey(game, world), out var bytes)) continue;
            if (!IndependentAtmosphere(world.Record, CheckAtmosphere(game, world, bytes))) return false;
            active++;
            if (!files.TryGetValue(AtmosphereKey(other, world), out var counterpart)) continue;
            if (!bytes.AsSpan().SequenceEqual(counterpart)) return false;
            paired++;
        }
        return active > 0 && (paired == 0 || paired == active) &&
            active + paired == files.Keys.Count(k => k.StartsWith(AtmosphereRoot, StringComparison.OrdinalIgnoreCase));
    }

    internal static void RemoveAtmosphere(ProjectArchive archive, Game game, World world)
    {
        CheckRegion(archive,game);
        archive.Entries.Remove(AtmosphereKey(game,world));
    }

    internal static string AtmospherePath(string directory, World world) =>
        Path.Combine(directory, "atmosphere", AtmosphereName(world));

    internal static bool HasAtmosphere(ProjectArchive? archive, Game? game = null, World? world = null)
    {
        if (archive is null) return false;
        if (game != null && world != null) return archive.Entries.ContainsKey(AtmosphereKey(game, world));
        var prefix = game == null ? AtmosphereRoot : AtmosphereRoot + game.Region + "/";
        return archive.Entries.Keys.Any(path => path.StartsWith(prefix, StringComparison.Ordinal));
    }

    private static byte[] CheckAtmosphere(Game game, World world, byte[] bytes)
    {
        if (!game.Worlds.Contains(world)) throw new InvalidDataException($"Unknown world {world.Code}.");
        return ValidateAtmosphere(world,bytes);
    }

    internal static byte[] ValidateAtmosphere(World world, byte[] bytes) =>
        GuestAtmosphere.Check(bytes,world.Record,world.Code);

    internal static byte[]? LoadAtmosphere(ProjectArchive? archive, Game game, World? world)
    {
        if (world == null || archive == null || !archive.Entries.TryGetValue(AtmosphereKey(game, world), out var bytes))
            return null;
        CheckRegion(archive, game);
        return CheckAtmosphere(game, world, bytes);
    }

    internal static IEnumerable<(string Path, byte[] Bytes)> AtmospherePackageEntries(Game game,
        IReadOnlyDictionary<string, byte[]>? files)
    {
        if (files == null) yield break;
        var prefix = AtmosphereRoot + game.Region + "/";
        foreach (var (path, bytes) in files)
        {
            if (!path.StartsWith(prefix, StringComparison.Ordinal)) continue;
            var world = game.Worlds.SingleOrDefault(w => AtmosphereKey(game, w) == path)
                ?? throw new InvalidDataException($"Unknown atmosphere level for {game.Region}: {path}");
            yield return (FormattableString.Invariant($"files/levels/{world.Record}/atmosphere.json"),
                CheckAtmosphere(game, world, bytes));
        }
    }

    internal static byte[]? ReadEditorAtmosphere(Game game, World world, string projectDirectory)
    {
        var directory = CheckProjectDirectory(game, projectDirectory);
        if (!HasProjectDirectory(Path.Combine(directory, "atmosphere"))) return null;
        try { return CheckAtmosphere(game, world, ReadFile(AtmospherePath(directory, world), AtmosphereLimit)); }
        catch (FileNotFoundException) { return null; }
    }

    internal static bool CaptureAtmosphere(ProjectArchive archive, Game game, World world, byte[] bytes)
    {
        CheckRegion(archive, game);
        var key = AtmosphereKey(game, world);
        if (archive.Entries.TryGetValue(key, out var saved) && bytes.AsSpan().SequenceEqual(saved)) return false;
        var entries = archive.Entries.Where(item => item.Key.StartsWith(AtmosphereRoot, StringComparison.Ordinal))
            .ToDictionary(item => item.Key, item => item.Value, StringComparer.Ordinal);
        entries[key] = CheckAtmosphere(game, world, bytes);
        return archive.ReplaceEntries(AtmosphereRoot, entries);
    }

    internal static string WriteAtmosphere(string directory, World world, byte[] bytes)
    {
        var path = AtmospherePath(directory, world);
        var parent = Path.GetDirectoryName(path)!;
        Directory.CreateDirectory(parent);
        CheckLink(parent);
        using var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        output.Write(bytes);
        return path;
    }
}
