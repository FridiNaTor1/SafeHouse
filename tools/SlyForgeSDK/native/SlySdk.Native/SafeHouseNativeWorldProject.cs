using System.Globalization;
using System.IO;
using System.Text.Json;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

internal static partial class SafeHouseNativeWorldProject
{
    private const string Root = "editor/native-worlds/";
    private const string Manifest = "mod.json";
    private const string Files = "files/";

    internal sealed record Snapshot(World World, int Format, string IndexPath, string WorldHash, byte[] ManifestBytes,
        IReadOnlyDictionary<string, byte[]> Parts);

    internal static bool HasSaved(ProjectArchive? archive) => archive is not null
        && archive.Entries.Keys.Any(path => path.StartsWith(Root, StringComparison.Ordinal));

    internal static int Count(ProjectArchive? archive, Game game, World? world = null)
    {
        if (archive is null) return 0;
        if (world is not null) return archive.Entries.ContainsKey(Folder(game, world) + Manifest) ? 1 : 0;
        return CountManifests(archive,RegionFolder(game));
    }

    // Project statistics belong to the saved document even if the corresponding
    // game installation has been disconnected or appears twice.
    internal static int CountSavedWorlds(ProjectArchive archive) =>
        CountManifests(archive,Root + "Europe/") + CountManifests(archive,Root + "USA/");

    private static int CountManifests(ProjectArchive archive, string folder)
    {
        return archive.Entries.Keys.Count(path => path.StartsWith(folder, StringComparison.Ordinal)
            && path.AsSpan(folder.Length).IndexOf('/') == path.Length - folder.Length - Manifest.Length - 1
            && path.EndsWith("/" + Manifest, StringComparison.Ordinal));
    }

    internal static bool Capture(ProjectArchive archive, Game game, World world, string projectDirectory)
    {
        CheckRegion(archive, game);
        var directory = CheckProjectDirectory(game, projectDirectory);
        var atmosphere = ReadEditorAtmosphere(game, world, directory);
        Dictionary<string, byte[]>? previous = null;
        if (HasPrefabData(archive, game, world))
        {
            // Validate the old authoring data before publishing a replacement from a fresh workspace.
            var prior = Read(archive, game, world).SingleOrDefault();
            previous = LoadPrefabs(archive, game, world, ref prior);
        }
        var manifestPath = Path.Combine(directory, Manifest);
        if (!File.Exists(manifestPath))
        {
            if (previous != null || HasProjectDirectory(Path.Combine(directory, "prefabs"))
                || Count(archive, game, world) > 0 || ReadParts(Path.Combine(directory, Files)).Count > 0)
                throw new InvalidDataException($"Missing Map Editor manifest for {world.Code}.");
            return atmosphere != null && CaptureAtmosphere(archive, game, world, atmosphere);
        }
        var manifest = ReadFile(manifestPath, ProjectArchive.MaxManifestSize);
        var parts = ReadParts(Path.Combine(directory, Files));
        var snapshot = CheckSnapshot(game, world, manifest, parts);
        var folder = Folder(game, world);
        var entries = parts.ToDictionary(part => folder + Files + part.Key, part => part.Value, StringComparer.Ordinal);
        if (entries.Count > 0) entries.Add(folder + Manifest, manifest);
        var prefabs = PrefabFolder(game, world);
        var templates = ReadPrefabFiles(directory, world, parts.Values.Sum(bytes => bytes.LongLength));
        if (previous != null) PreservePrefabs(previous, templates);
        if (templates.Count == 0 && atmosphere == null) return archive.ReplaceEntries(folder, entries);
        if (templates.Count > 0)
        {
            entries.Add(prefabs + Source, PrefabSource(game, snapshot, templates));
            if (parts.Count == 0) entries.Add(prefabs + Manifest, manifest);
            foreach (var (name, bytes) in templates) entries.Add(prefabs + name, bytes);
        }
        var skyKey = AtmosphereKey(game, world);
        if (atmosphere != null) entries.Add(skyKey, atmosphere);
        // Validate the entire change before replacing any entries. A checkpoint
        // without an atmosphere file must preserve the last applied settings.
        foreach (var (path, bytes) in archive.Entries)
            if (path.StartsWith("editor/", StringComparison.Ordinal) && !path.StartsWith(folder, StringComparison.Ordinal)
                && !path.StartsWith(prefabs, StringComparison.Ordinal)
                && (atmosphere == null || path != skyKey)) entries.Add(path, bytes);
        return archive.ReplaceEntries("editor/", entries);
    }

    internal static void Restore(ProjectArchive archive, Game game, World world, string projectDirectory)
    {
        var directory = CheckProjectDirectory(game, projectDirectory);
        var snapshot = Read(archive, game, world).SingleOrDefault();
        var templates = LoadPrefabs(archive, game, world, ref snapshot);
        var atmosphere = LoadAtmosphere(archive, game, world);
        // Only a known world of the same installation can be offered as a sky source.
        // Capture and F5 continue to read the current world's file exclusively.
        var sources = game.Worlds.Where(source => source.Record != world.Record && HasAtmosphere(archive, game, source))
            .Select(source => (source, bytes: LoadAtmosphere(archive, game, source)!)).ToArray();
        if (snapshot != null) Write(snapshot, directory);
        else if ((atmosphere != null || sources.Length != 0) && Directory.Exists(directory) && Directory.EnumerateFileSystemEntries(directory).Any())
            throw new InvalidDataException("The Map Editor needs an empty staging directory to restore a project.");
        if (atmosphere != null) WriteAtmosphere(directory, world, atmosphere);
        foreach (var (source, bytes) in sources) WriteAtmosphere(directory, source, bytes);
        if (templates.Count == 0) return;
        var destination = Directory.CreateDirectory(Path.Combine(directory, "prefabs"));
        foreach (var (name, bytes) in templates)
            File.WriteAllBytes(Path.Combine(destination.FullName, name), bytes);
    }

    internal static Snapshot[] Read(ProjectArchive archive, Game game, World? selection = null)
    {
        var region = RegionFolder(game);
        var catalog = archive.Entries.Where(entry => entry.Key.StartsWith(
            selection is null ? region : Folder(game, selection), StringComparison.Ordinal))
            .GroupBy(entry => entry.Key[region.Length..].Split('/', 2)[0], StringComparer.Ordinal);
        var snapshots = new List<Snapshot>();
        foreach (var group in catalog)
        {
            CheckRegion(archive, game);
            if (!int.TryParse(group.Key, NumberStyles.None, CultureInfo.InvariantCulture, out var record)
                || game.Worlds.SingleOrDefault(world => world.Record == record) is not { } world)
                throw new InvalidDataException("A saved Map Editor world is unavailable in this installation.");
            var folder = Folder(game, world);
            if (!archive.Entries.TryGetValue(folder + Manifest, out var manifest))
                throw new InvalidDataException($"The project is missing the Map Editor manifest for {world.Code}.");
            var parts = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
            foreach (var (path, bytes) in group)
            {
                if (path == folder + Manifest) continue;
                var prefix = folder + Files;
                if (!path.StartsWith(prefix, StringComparison.Ordinal) || !parts.TryAdd(path[prefix.Length..], bytes))
                    throw new InvalidDataException($"Invalid or duplicate Map Editor project part '{path}'.");
            }
            if (parts.Count == 0) throw new InvalidDataException($"The saved Map Editor world {world.Code} has no parts.");
            snapshots.Add(CheckSnapshot(game, world, manifest, parts));
        }
        return snapshots.ToArray();
    }

    internal static void Write(Snapshot snapshot, string directory)
    {
        if (Directory.Exists(directory) && Directory.EnumerateFileSystemEntries(directory).Any())
            throw new InvalidDataException("The Map Editor needs an empty staging directory to restore a project.");
        Directory.CreateDirectory(directory);
        foreach (var (part, bytes) in snapshot.Parts)
        {
            var path = Path.Combine(directory, Files, part);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllBytes(path, bytes);
        }
        File.WriteAllBytes(Path.Combine(directory, Manifest), snapshot.ManifestBytes);
    }

    private static Snapshot CheckSnapshot(Game game, World world, byte[] bytes, IReadOnlyDictionary<string, byte[]> parts)
    {
        try { return ParseSnapshot(game, world, bytes, parts); }
        catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException or FormatException)
        {
            throw new InvalidDataException($"Invalid Map Editor manifest or source index for {world.Code}: {ex.Message}", ex);
        }
    }

    private static Snapshot ParseSnapshot(Game game, World world, byte[] bytes, IReadOnlyDictionary<string, byte[]> parts)
    {
        if (!game.Worlds.Contains(world) || bytes.Length is 0 or > ProjectArchive.MaxManifestSize)
            throw new InvalidDataException("The saved Map Editor manifest is invalid for this installation.");

        using var installation = JsonDocument.Parse(File.ReadAllBytes(game.ManifestPath));
        var installed = installation.RootElement;
        var format = installed.GetProperty("format_version").GetInt32();
        var indexPath = installed.GetProperty("worlds").EnumerateArray().Single(item => item.GetProperty("record").GetInt32() == world.Record)
            .GetProperty("path").GetString();
        if (indexPath is null || !indexPath.StartsWith($"Worlds/{world.Code}/", StringComparison.Ordinal))
            throw new InvalidDataException($"The original index for {world.Code} is invalid.");
        ProjectArchive.ValidatePath(indexPath);

        using var metadata = JsonDocument.Parse(bytes);
        var manifest = metadata.RootElement;
        if (manifest.EnumerateObject().GroupBy(p => p.Name, StringComparer.Ordinal).Any(group => group.Count() > 1))
            throw new InvalidDataException($"Duplicate field in the Map Editor manifest for {world.Code}.");
        var regions = manifest.GetProperty("regions");
        if (manifest.GetProperty("format").GetString() != "safehouse-mod"
            || manifest.GetProperty("format_version").GetInt32() != 1
            || manifest.GetProperty("game").GetString() != "sly3"
            || manifest.GetProperty("files_format").GetInt32() != format
            || regions.GetArrayLength() != 1 || regions[0].GetString() != game.Region)
            throw new InvalidDataException("The saved Map Editor files use a different game edition or extraction format.");

        var sources = manifest.GetProperty("worlds");
        if (parts.Count == 0 && sources.GetArrayLength() == 0)
            return new Snapshot(world, format, indexPath, "", bytes, parts);
        if (parts.Count == 0 || sources.GetArrayLength() != 1 || sources[0].GetProperty("record").GetInt32() != world.Record
            || sources[0].GetProperty("path").GetString() != indexPath)
            throw new InvalidDataException($"The Map Editor save must target only the original world {world.Code}.");
        var hash = OriginalHash(game, indexPath);
        if (!string.Equals(hash, sources[0].GetProperty("fnv64").GetString(), StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"The original world {world.Code} differs from the saved Map Editor world's source.");
        foreach (var (part, _) in parts)
        {
            ProjectArchive.ValidatePath(part);
            if (!part.StartsWith($"Worlds/{world.Code}/World/", StringComparison.Ordinal)
                || part.Contains("..", StringComparison.Ordinal))
                throw new InvalidDataException($"The Map Editor save contains a file outside the selected world: {part}.");
        }
        return new Snapshot(world, format, indexPath, hash, bytes, parts);
    }

    private static string OriginalHash(Game game, string indexPath)
    {
        using var index = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(game.DataDirectory, indexPath)));
        var hash = index.RootElement.GetProperty("fnv64").GetString();
        if (hash is not { Length: 16 } || !hash.All(Uri.IsHexDigit))
            throw new InvalidDataException($"Invalid source world hash in {indexPath}.");
        return hash.ToLowerInvariant();
    }

    private static Dictionary<string, byte[]> ReadParts(string root)
    {
        var parts = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        if (!HasProjectDirectory(root)) return parts;
        var directories = new Stack<string>();
        directories.Push(root);
        long total = 0;
        while (directories.TryPop(out var folder))
        {
            CheckLink(folder);
            foreach (var path in Directory.EnumerateFileSystemEntries(folder))
            {
                CheckLink(path);
                if (Directory.Exists(path))
                {
                    directories.Push(path);
                    continue;
                }
                if (parts.Count >= ProjectArchive.MaxEntryCount - 1)
                    throw new InvalidDataException("The Map Editor save has too many files for a SlyForge project.");
                var bytes = ReadFile(path, Math.Min(ProjectArchive.MaxEntrySize, ProjectArchive.MaxArchiveSize - total));
                total += bytes.Length;
                var local = Path.GetRelativePath(root, path).Replace('\\', '/');
                if (!parts.TryAdd(local, bytes))
                    throw new InvalidDataException($"Duplicate Map Editor project part '{local}'.");
            }
        }
        return parts;
    }

    private static byte[] ReadFile(string path, long limit)
    {
        CheckLink(path);
        using var input = File.OpenRead(path);
        if (input.Length > limit)
            throw new InvalidDataException($"The Map Editor file '{Path.GetFileName(path)}' exceeds the SlyForge project limit.");
        var bytes = new byte[(int)input.Length];
        input.ReadExactly(bytes);
        return bytes;
    }

    private static void CheckLink(string path)
    {
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException($"A Map Editor project path is a symbolic link: {path}.");
    }

    // Directory.Exists also returns false for a file or an access failure. Never interpret
    // these as an intentional removal of all previously saved parts or templates.
    private static bool HasProjectDirectory(string path)
    {
        FileAttributes attributes;
        try { attributes = File.GetAttributes(Path.TrimEndingDirectorySeparator(path)); }
        catch (FileNotFoundException) { return false; }
        catch (DirectoryNotFoundException) { return false; }
        if ((attributes & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory)
            throw new InvalidDataException($"Expected an unlinked Map Editor directory at '{path}'.");
        return true;
    }

    private static string CheckProjectDirectory(Game game, string directory)
    {
        var target = Path.GetFullPath(directory);
        var relative = Path.GetRelativePath(game.DataDirectory, target);
        if (!Path.IsPathRooted(relative) && relative != ".."
            && !relative.StartsWith($"..{Path.DirectorySeparatorChar}", StringComparison.Ordinal))
            throw new InvalidDataException("The Map Editor project must be stored outside the original game installation.");
        for (var parent = new DirectoryInfo(target); parent != null; parent = parent.Parent)
            if (parent.Exists) CheckLink(parent.FullName);
        return target;
    }

    private static void CheckRegion(ProjectArchive archive, Game game)
    {
        if (!archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
            throw new InvalidDataException("Select the original Map Editor project's game edition on Welcome.");
    }

    private static string RegionFolder(Game game) => Root + game.Region + "/";
    private static string Folder(Game game, World world) => FormattableString.Invariant($"{RegionFolder(game)}{world.Record:D3}/");
}
