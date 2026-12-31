using System.IO;
using System.Text.Json;
using Microsoft.Win32;

namespace SlySdk.Native;

internal static class SafeHouseInstallations
{
    private const string RuntimeName = "Sly3-Release.exe";
    private const string InstallationName = "installation.json";
    private const string ManifestName = "extraction_manifest.json";
    private static readonly string[] GameFolders = ["sly3", "sly3-pal", "sly3-usa", "sly3-europe"];
    private static readonly StringComparer Paths = StringComparer.OrdinalIgnoreCase;
    internal static readonly string BundledRuntimePath = Path.Combine(AppContext.BaseDirectory, "WorldEditor", RuntimeName);

    internal static readonly string GuestRuntimePath = Path.Combine(AppContext.BaseDirectory, "GuestRuntime", RuntimeName);

    // A standalone SDK can travel with a portable launcher. Only an explicit
    // adjacent marker opts Studio into this profile. It never contains a path.
    internal static readonly string? PairedRoot = PairedStudioRoot(AppContext.BaseDirectory);
    internal static string? PairedStudioRoot(string app)
    {
        if (!File.Exists(Path.Combine(app, "portable.studio"))) return null;
        var sdk = new DirectoryInfo(app);
        if (!Paths.Equals(sdk.Name, "SlyForge") || sdk.Parent is not { Parent: { } root } bin ||
            !Paths.Equals(bin.Name, "bin") || !File.Exists(Path.Combine(root.FullName, "portable.txt")))
            return null;
        return root.FullName;
    }

    internal static string StudioData => PairedRoot is string root
        ? Path.Combine(root, "data", "studio")
        : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            // A side-by-side development install discovers the same game
            // folders but never upgrades a stable Studio profile in place.
            File.Exists(Path.Combine(AppContext.BaseDirectory, "dev.studio")) ? "SlyModTools-Dev" : "SlyModTools");

    // Keep the map editor and classic package exporter on the original desktop build.
    internal static Installation GuestRuntime(Installation game) => File.Exists(GuestRuntimePath)
        ? game with { RuntimePath = GuestRuntimePath, RuntimeDependencyDirectories = null } : game;

    // Test one supported edition at a time. Never persist an automatic fallback as a preference.
    internal static Installation? ForPlaytest(IReadOnlyList<string> regions, Installation? selected,
        IReadOnlyList<Installation> installed, bool guest)
    {
        bool Supports(Installation game) => regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase);
        bool Runnable(Installation game) => File.Exists((guest ? GuestRuntime(game) : game).RuntimePath);
        var current = selected != null && Supports(selected) ? selected : null;
        if (current != null && Runnable(current)) return current;
        return installed.FirstOrDefault(game => Supports(game) && Runnable(game))
            ?? current ?? installed.FirstOrDefault(Supports);
    }

    internal sealed record World(int Record, string Code);

    internal sealed record Installation(
        string ManifestPath, string DataDirectory, string Region, string? RuntimePath, IReadOnlyList<World> Worlds,
        string? SettingsPath = null)
    {
        internal IReadOnlyList<string>? RuntimeDependencyDirectories { get; init; }
    }

    public static IReadOnlyList<Installation> Discover(string? linkedManifest = null, string? linkedRuntime = null)
    {
        var local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        var launcher = PairedRoot ?? LauncherDirectory(local);
        var installed = new List<Installation>();
        var portable = PairedRoot ?? PortableRoot(linkedRuntime) ?? PortableRoot(launcher);
        if (portable is not null)
            installed.AddRange(DiscoverProfile(Path.Combine(portable, "data"), portable));
        if (PairedRoot is null && local.Length > 0)
        {
            installed.AddRange(DiscoverProfile(Path.Combine(local, "SafeHouse"), launcher));
            installed.AddRange(DiscoverProfile(Path.Combine(local, "ProjectCane"), launcher));
        }
        if (PairedRoot is null && PortableRoot(linkedManifest) is string linkedPortable && !Paths.Equals(linkedPortable, portable))
            installed.AddRange(DiscoverProfile(Path.Combine(linkedPortable, "data"), linkedPortable));

        if (AbsolutePath(linkedManifest) is string saved)
        {
            var linked = installed.FirstOrDefault(entry => Paths.Equals(entry.ManifestPath, ExtractionPath(saved)));
            if (linked is not null)
                installed.Insert(0, linked with { RuntimePath = ExistingRuntime(linkedRuntime) ?? linked.RuntimePath });
            else if (TryParse(saved, linkedRuntime) is { } manual)
                installed.Insert(0, manual with { RuntimePath = manual.RuntimePath ?? LauncherRuntime(launcher),
                    SettingsPath = PairedRoot is string root ? ReadGameSettings(Path.Combine(root, "data")) : manual.SettingsPath });
        }
        return PreferBundledRuntime(installed.DistinctBy(entry => entry.Region, StringComparer.OrdinalIgnoreCase));
    }

    internal static IReadOnlyList<Installation> PreferBundledRuntime(IEnumerable<Installation> installed)
    {
        var bundled = ExistingRuntime(BundledRuntimePath);
        return installed.Select(entry => bundled is null ? entry : entry with { RuntimePath = bundled }).ToArray();
    }

    internal static IReadOnlyList<Installation> DiscoverProfile(string profileDirectory, string? launcherDirectory)
    {
        using var config = TryReadConfig(Path.Combine(profileDirectory, "config", "launcher.json"));
        var preferences = config?.RootElement ?? default;
        var lastRegion = RegionName(StringProperty(Property(preferences, "regions"), "sly3"));
        var configuredRuntime = StringProperty(preferences, "runtime_dir");
        var tools = PortableRoot(launcherDirectory) is not null && configuredRuntime is not null
            ? Path.Combine(profileDirectory, "user", "runtime", "bin") : configuredRuntime;
        var runtimeOverride = RuntimeIn(tools);
        var launcher = LauncherRuntime(launcherDirectory);
        var settings = FindGameSettings(profileDirectory, preferences) ?? SharedGameSettings();
        var defaultRoot = Path.Combine(profileDirectory, "installations");
        var customRoot = AbsolutePath(StringProperty(preferences, "install_dir"));
        var remembered = Property(Property(preferences, "install_paths"), "sly3");
        var directories = GameFolders.Select(folder => Path.Combine(defaultRoot, folder));
        if (customRoot is not null)
            directories = directories.Concat(GameFolders.Select(folder => Path.Combine(customRoot, folder)));
        if (remembered.ValueKind == JsonValueKind.Array)
            directories = directories.Concat(remembered.EnumerateArray().Select(value => AbsolutePath(StringValue(value))).OfType<string>());

        return directories.Distinct(Paths)
            .Where(directory => File.Exists(Path.Combine(directory, InstallationName)))
            .Select(directory => TryParse(Path.Combine(directory, ManifestName),
                runtimeOverride ?? PortableRuntime(PortableRoot(directory)) ?? launcher))
            .OfType<Installation>()
            .Select(entry => entry with { SettingsPath = settings })
            .DistinctBy(entry => entry.Region, StringComparer.OrdinalIgnoreCase)
            .OrderByDescending(entry => entry.Region == lastRegion)
            .ToArray();
    }

    public static Installation Parse(string manifestPath, string? runtimePath = null)
    {
        var manifest = ExtractionPath(Path.GetFullPath(manifestPath));
        if (!File.Exists(manifest))
            throw new InvalidDataException("Het SafeHouse-extractiemanifest ontbreekt. Selecteer een uitgepakte Sly 3-installatie.");

        using var stream = File.OpenRead(manifest);
        using var content = JsonDocument.Parse(stream);
        var root = content.RootElement;
        if (StringProperty(root, "game") != "sly3" || StringProperty(root, "format") != "sly3-files")
            throw new InvalidDataException("Dit manifest hoort niet bij uitgepakte Sly 3-gamebestanden.");
        var discRegion = DiscRegion(StringProperty(root, "disc"))
            ?? DiscRegion(StringProperty(root, "executable"));
        var statedRegion = StringProperty(root, "region");
        var region = statedRegion is null ? discRegion : RegionName(statedRegion);
        if (region is null || (discRegion is not null && region != discRegion))
            throw new InvalidDataException("De regio in het Sly 3-manifest is onduidelijk. Kies een PAL- of USA-installatie.");
        var records = Property(root, "worlds");
        if (records.ValueKind != JsonValueKind.Array)
            throw new InvalidDataException("Het Sly 3-manifest bevat geen wereldlijst.");

        var directory = Path.GetDirectoryName(manifest)!;
        var ids = new HashSet<int>();
        var worlds = new List<World>();
        foreach (var record in records.EnumerateArray())
        {
            var id = Property(record, "record");
            var code = StringProperty(record, "code");
            if (id.ValueKind != JsonValueKind.Number || !id.TryGetInt32(out int number) || number < 0
                || string.IsNullOrWhiteSpace(code) || !ids.Add(number))
                throw new InvalidDataException("Ongeldig of dubbel wereldrecord in het Sly 3-manifest.");
            if (ExistingWorld(directory, StringProperty(record, "path")))
                worlds.Add(new World(number, code));
        }
        if (worlds.Count == 0)
            throw new InvalidDataException("Geen uitgepakte wereldbestanden gevonden bij dit Sly 3-manifest.");

        var runtime = ExistingRuntime(runtimePath) ?? ExistingRuntime(BundledRuntimePath)
            ?? PortableRuntime(PortableRoot(manifest)) ?? LauncherRuntime(directory);
        var portable = PortableRoot(manifest) ?? PortableRoot(runtime);
        portable = PairedRoot ?? portable;
        var settings = (portable is null ? null : ReadGameSettings(Path.Combine(portable, "data"))) ?? SharedGameSettings();
        return new Installation(manifest, directory, region, runtime, worlds.AsReadOnly(), settings);
    }

    private static bool ExistingWorld(string directory, string? relative)
    {
        if (string.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative)
            || relative.Split('/', '\\').Any(segment => segment is "" or "." or ".." || segment.Contains(':')))
            return false;
        return File.Exists(Path.Combine(directory, relative));
    }

    private static string ExtractionPath(string path) => Paths.Equals(Path.GetFileName(path), InstallationName)
        ? Path.Combine(Path.GetDirectoryName(path)!, ManifestName) : path;

    private static string? RegionName(string? region) => region?.Trim().ToLowerInvariant() switch
    {
        "europe" or "europe v1.00" or "pal" => "Europe",
        "usa" or "ntsc-u" => "USA",
        _ => null
    };

    private static string? DiscRegion(string? disc)
    {
        if (disc is null) return null;
        if (disc.Contains("SCES-53409", StringComparison.OrdinalIgnoreCase)
            || disc.Equals("SCES_534.09", StringComparison.OrdinalIgnoreCase))
            return "Europe";
        if (disc.Contains("SCUS-97464", StringComparison.OrdinalIgnoreCase)
            || disc.Equals("SCUS_974.64", StringComparison.OrdinalIgnoreCase))
            return "USA";
        return null;
    }

    private static JsonElement Property(JsonElement value, string name) =>
        value.ValueKind == JsonValueKind.Object && value.TryGetProperty(name, out var property) ? property : default;

    private static string? StringValue(JsonElement value) => value.ValueKind == JsonValueKind.String ? value.GetString() : null;

    private static string? StringProperty(JsonElement value, string name) => StringValue(Property(value, name));

    private static JsonDocument? TryReadConfig(string path)
    {
        if (!File.Exists(path)) return null;
        try
        {
            using var stream = File.OpenRead(path);
            return JsonDocument.Parse(stream);
        }
        catch (Exception problem) when (problem is IOException or UnauthorizedAccessException or JsonException)
        {
            return null;
        }
    }

    private static Installation? TryParse(string manifest, string? runtime)
    {
        try { return Parse(manifest, runtime); }
        catch (Exception problem) when (problem is IOException or InvalidDataException or UnauthorizedAccessException or JsonException or ArgumentException)
        {
            return null;
        }
    }

    private static string? AbsolutePath(string? path)
    {
        if (string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path)) return null;
        try { return Path.GetFullPath(path); }
        catch (Exception problem) when (problem is ArgumentException or NotSupportedException or IOException) { return null; }
    }

    private static string? LauncherDirectory(string local)
    {
        const string uninstall = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\SafeHouse";
        const string legacy = @"Software\SafeHouse\Launcher";
        try
        {
            foreach (var key in new[] { uninstall, legacy })
            {
                using var entry = Registry.CurrentUser.OpenSubKey(key);
                var location = AbsolutePath(entry?.GetValue("InstallLocation") as string);
                if (Directory.Exists(location)) return location;
            }
        }
        catch (Exception problem) when (problem is System.Security.SecurityException or IOException or UnauthorizedAccessException) { }
        return local.Length == 0 ? null : Path.Combine(local, "Programs", "SafeHouse");
    }

    private static string? PortableRoot(string? path)
    {
        if (AbsolutePath(path) is not string full) return null;
        var directory = Directory.Exists(full) ? full : Path.GetDirectoryName(full);
        // The launcher marks the portable root beside bin and data.
        for (var level = 0; level < 4 && directory is not null; level++, directory = Path.GetDirectoryName(directory))
            if (File.Exists(Path.Combine(directory, "portable.txt"))) return directory;
        return null;
    }

    private static string? ExistingRuntime(string? path) => AbsolutePath(path) is string runtime
        && Paths.Equals(Path.GetFileName(runtime), RuntimeName) && File.Exists(runtime) ? runtime : null;

    private static string? RuntimeIn(string? directory) => AbsolutePath(directory) is string path
        ? ExistingRuntime(Path.Combine(path, RuntimeName)) : null;

    private static string? SharedGameSettings()
    {
        if (PairedRoot is not null) return null;
        var local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        return local.Length == 0 ? null : ReadGameSettings(Path.Combine(local, "SafeHouse"));
    }

    private static string? ReadGameSettings(string profile)
    {
        using var config = TryReadConfig(Path.Combine(profile, "config", "launcher.json"));
        return FindGameSettings(profile, config?.RootElement ?? default);
    }

    private static string GameUserRoot(string profile, JsonElement config) =>
        AbsolutePath(StringProperty(config, "user_dir")) is string custom && Directory.Exists(custom)
            ? custom : Path.Combine(profile, "user");

    // A launcher profile can have a custom save location before its first Settings.ini.
    internal static string ProfileMods(string profile)
    {
        using var config = TryReadConfig(Path.Combine(profile, "config", "launcher.json"));
        return Path.Combine(GameUserRoot(profile, config?.RootElement ?? default), "sly3", "Mods");
    }

    private static string? FindGameSettings(string profile, JsonElement config)
    {
        var file = Path.Combine(GameUserRoot(profile, config), "sly3", "Settings.ini");
        return File.Exists(file) ? file : null;
    }

    private static string? LauncherRuntime(string? directory) => AbsolutePath(directory) is string path
        ? RuntimeIn(Path.Combine(path, "bin")) ?? RuntimeIn(path) : null;

    private static string? PortableRuntime(string? root)
    {
        if (root is null) return null;
        var profile = Path.Combine(root, "data");
        using var config = TryReadConfig(Path.Combine(profile, "config", "launcher.json"));
        var downloaded = StringProperty(config?.RootElement ?? default, "runtime_dir") is not null
            ? RuntimeIn(Path.Combine(profile, "user", "runtime", "bin")) : null;
        return downloaded ?? LauncherRuntime(root);
    }
}
