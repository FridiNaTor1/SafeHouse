using SlySdk.Native;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;

internal static class Program
{
    private const string Usage = """
        SlyForge.Portable new <new-folder>/Mod.slyn [--template cpp|c|camera|ui] [--author name] [--region both|PAL|USA]
        SlyForge.Portable extract <snapshot.slyn> <new-folder>/Mod.slyn
        SlyForge.Portable sync <checkout.slyn>
        SlyForge.Portable shader-info <snapshot.slyn> [--save-copy <new-file.slyn>]
        SlyForge.Portable inspect <mod.sly3mod> [filters]  (alias --inspect)
        SlyForge.Portable check <project.slyn|mod.sly3mod> [filters]
        SlyForge.Portable build <project.slyn> [-o <mod.sly3mod>] [filters] [--replace]
        SlyForge.Portable combine <PAL.slyn> <USA.slyn> -o <mod.sly3mod> [filters] [--replace]
        SlyForge.Portable targets
        Filters: --region both|PAL|USA   --family standalone|ability|vehicle   --target all|<name from targets>
        Targets include windows-x64, windows-arm64, macos-x64, macos-arm64, linux-x64, linux-arm64, steamdeck,
        android-arm64, android-x64, ios-arm64, switch and switch2. The target never changes the package bytes.
        For check or inspect, --host 504bc81 --target <name> explicitly checks the old source's v3 host gate.
        Projects use live checkout files when a workspace marker exists. Add --snapshot to use the archive alone.
        New projects target Europe and USA. Filters only verify existing regions and never widen a package.
        Inspect reads legacy v1/v2 metadata only. For v3 it validates the guest package and reports its requirements.
        Target advice describes required host features. It does not test a device, installation or game.
        """;
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web) { WriteIndented = true };

    private static void Print(object result) => Console.WriteLine(JsonSerializer.Serialize(result, Json));
    // Keep the historical CMake gate separate from advice for updated builds.
    // The target selects a report, never a different compiler or payload.
    private const string Baseline = "504bc81";
    private sealed record Backend(string Name, string Architecture, bool BaselineGuestHost,
        bool BaselineDefault, string Requirement)
    {
        public string BaselineRevision => Baseline;
        public bool RequiresUpdatedV3Host => !BaselineGuestHost;
        public bool DeviceTested => false;
    }
    private static readonly Backend[] Backends = [
        new("windows-x64", "x86_64", true, true, "Windows x64 MinGW game with v3 support enabled."),
        new("windows-arm64", "arm64", false, false, "An updated native Windows ARM64 guest host is required."),
        new("macos-x64", "x86_64", false, false, "An updated macOS guest host for Intel is required."),
        new("macos-arm64", "arm64", false, false, "An updated macOS guest host for Apple Silicon is required."),
        new("linux-x64", "x86_64", true, true, "Linux x64 game with v3 support enabled."),
        new("linux-arm64", "arm64", true, false, "Enable SLY_RUNTIME, SLY_RUNTIME_WASM and SLY_RUNTIME_BEHAVIOR on Linux ARM64."),
        new("steamdeck", "x86_64", true, true, "Native Linux x64 game with v3 support enabled. Check handheld controls."),
        new("android-arm64", "arm64", false, false, "An updated Android arm64-v8a guest host is required, including on Quest."),
        new("android-x64", "x86_64", false, false, "Requires a separate Android x86_64 build with an updated guest host."),
        new("ios-arm64", "arm64", false, false, "An updated iOS or iPadOS guest host is required."),
        new("switch", "arm64", false, false, "An updated Switch guest host is required."),
        new("switch2", "arm64", false, false, "An updated Switch 2 guest host is required.")
    ];

    private static string[] Regions(string value) => value.ToLowerInvariant() switch {
        "pal" or "europe" => ["Europe"], "usa" => ["USA"], "both" => ["Europe", "USA"],
        _ => throw new ArgumentException("Expected PAL, USA or both.")
    };

    private static Backend Target(string name)
    {
        name = name.ToLowerInvariant() switch {
            "windows" or "win-x64" or "windows-x86_64" => "windows-x64",
            "win-arm64" or "windows-aarch64" => "windows-arm64",
            "osx-x64" or "macos-x86_64" or "macos-intel" => "macos-x64",
            "osx-arm64" or "macos-aarch64" or "apple-silicon" => "macos-arm64",
            "ubuntu" or "linux" or "ubuntu-x64" or "linux-x86_64" => "linux-x64",
            "ubuntu-arm64" or "linux-aarch64" or "steamframe" => "linux-arm64",
            "steamos" or "steam-deck" => "steamdeck",
            "android" or "android-arm64-v8a" or "quest" => "android-arm64",
            "android-x86_64" => "android-x64",
            "ios" or "ipados" or "ipados-arm64" => "ios-arm64",
            "switch-2" => "switch2",
            var other => other
        };
        return Backends.SingleOrDefault(x => x.Name == name) ?? throw new ArgumentException("Unknown target. Run targets.");
    }

    private static ProjectArchive Read(string file, bool snapshot)
    {
        if (!Path.GetExtension(file).Equals(".slyn", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Expected a .slyn project.");
        var project = ProjectArchive.Load(file);
        if (!GuestWorkspace.IsGuest(project) || project.Game != "sly3")
            throw new InvalidDataException("Expected a Sly 3 guest project (slyforge.guest/1).");
        if (!snapshot && File.Exists(Path.Combine(Path.GetDirectoryName(file)!, GuestWorkspace.Marker)))
            GuestWorkspace.Load(project, file);
        return project;
    }

    private sealed record Build(GuestBuild.Result Result, GuestLibrary.Info Info);
    private static async Task<Build> Compile(ProjectArchive source, string folder, CancellationToken token)
    {
        // Work in a fresh checkout. A failed build never touches the user's dist,
        // grants, marker or loose edits. Use Studio's exact v3 writer and validator.
        var file = GuestWorkspace.CreateRecovered(source, Path.Combine(folder, "Build.slyn"));
        var project = ProjectArchive.Load(file);
        var workspace = GuestWorkspace.Load(project, file);
        var result = await GuestBuild.Build(workspace, project, token, Console.Error.WriteLine);
        return new(result, GuestLibrary.InspectBuild(result));
    }

    private static void ComparePayload(Build left, Build right)
    {
        // Compare the entire shared payload. Saved world files are validated and
        // compared separately against their own edition after the combined build.
        bool withProfiles = left.Info.Atmospheres.Length != 0 || right.Info.Atmospheres.Length != 0;
        Dictionary<string, string> Inventory(Build build)
        {
            if (build.Info.LocalVehicleWorld != null)
                throw new InvalidDataException("Local vehicle links still require their own region.");
            using var zip = ZipFile.OpenRead(build.Result.Package);
            var contents = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (var item in zip.Entries)
            {
                if (GuestLevelParts.IsLevelFile(item.FullName) || GuestAtmosphere.IsProfile(item.FullName)) continue;
                using var input = item.Open();
                if (item.FullName == "mod.json")
                {
                    var doc = JsonNode.Parse(input)!.AsObject();
                    doc.Remove("regions");
                    doc.Remove("levelParts");
                    doc.Remove("atmospheres");
                    if (withProfiles)
                        doc["permissions"] = JsonSerializer.SerializeToNode(GuestAtmosphere.RequestPermissions(build.Info.Permissions));
                    contents.Add(item.FullName, doc.ToJsonString());
                }
                else contents.Add(item.FullName, Convert.ToHexString(SHA256.HashData(input)));
            }
            return contents;
        }
        if ((left.Info.LevelParts.Length == 0) != (right.Info.LevelParts.Length == 0))
            throw new InvalidDataException("A regional level package needs saved edits for both editions.");
        var a = Inventory(left);
        var b = Inventory(right);
        foreach (var path in a.Keys.Union(b.Keys, StringComparer.Ordinal))
            if (!a.TryGetValue(path, out var item) || b.GetValueOrDefault(path) != item)
                throw new InvalidDataException($"Region payloads differ at {path}. Keep the editions separate.");
    }

    private static void VerifyEdition(Build regional, Build combined, string edition)
    {
        var original = regional.Info.LevelPartsFor(edition);
        var selected = combined.Info.LevelPartsFor(edition);
        if (original.Length != selected.Length)
            throw new InvalidDataException($"Missing level data for {edition}.");
        using var source = ZipFile.OpenRead(regional.Result.Package);
        using var result = ZipFile.OpenRead(combined.Result.Package);
        var profiles = regional.Info.AtmospheresFor(edition);
        if (!profiles.SequenceEqual(combined.Info.AtmospheresFor(edition)))
            throw new InvalidDataException($"Atmosphere records changed for {edition}.");
        foreach (var profile in profiles)
        {
            using var a = source.GetEntry(profile.ArchivePath)!.Open();
            using var b = result.GetEntry(profile.ArchivePath)!.Open();
            if (!SHA256.HashData(a).AsSpan().SequenceEqual(SHA256.HashData(b)))
                throw new InvalidDataException($"Atmosphere changed for {edition}, world {profile.Record}.");
        }
        foreach (var (before, after) in original.Zip(selected))
        {
            if (after.Region != edition || before != (after with { Region = null }))
                throw new InvalidDataException($"Level metadata changed for {edition}.");
            using var a = source.GetEntry(before.ArchivePath)!.Open();
            using var b = result.GetEntry(after.ArchivePath)!.Open();
            if (!SHA256.HashData(a).AsSpan().SequenceEqual(SHA256.HashData(b)))
                throw new InvalidDataException($"Level payload changed for {edition}: {before.Path}.");
        }
    }

    private static string Publish(Build build, string output, bool replace)
    {
        if (!Path.GetExtension(output).Equals(".sly3mod", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Output must end in .sly3mod.");
        ProjectArchive.ValidatePath(Path.GetFileName(output));
        var parent = Path.GetDirectoryName(output)!;
        for (string? path = output; path != null; path = Path.GetDirectoryName(path))
            if ((File.Exists(path) || Directory.Exists(path)) && (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException("Linked destination: " + path);
        if (File.Exists(output) && !replace)
            throw new IOException("Destination exists. Choose a new output or pass --replace.");
        Directory.CreateDirectory(parent);
        string temporary = Path.Combine(parent, ".slyforge-" + Guid.NewGuid().ToString("N") + ".sly3mod");
        try
        {
            File.Copy(build.Result.Package, temporary);
            using (var stream = File.OpenRead(temporary))
                if (Convert.ToHexString(SHA256.HashData(stream)) != build.Result.Sha256)
                    throw new IOException("Package changed during publication.");
            File.Move(temporary, output, replace);
            return output;
        }
        finally { File.Delete(temporary); }
    }

    private static async Task<int> Main(string[] args)
    {
        if (args is [] or ["--help"] or ["-h"]) { Console.WriteLine(Usage); return 0; }
        if (args is ["targets"]) { Print(Backends); return 0; }
        try
        {
            if (args is ["shader-info", ..]) {
                Print(ShaderProjectCli.Inspect(args));
                return 0;
            }
            bool inspect = args[0] is "inspect" or "--inspect";
            var verb = args[0] switch { "unpack" => "extract", "pack" => "build", _ when inspect => "check", var v => v };
            if (verb is not ("new" or "extract" or "sync" or "check" or "build" or "combine"))
                throw new ArgumentException(Usage);
            int start = verb is "extract" or "combine" ? 3 : 2;
            if (args.Length < start || args[1..start].Any(p => p.StartsWith('-'))) throw new ArgumentException(Usage);
            var file = Path.GetFullPath(args[1]);
            var flags = new Dictionary<string, string>(StringComparer.Ordinal);
            for (var i = start; i < args.Length; i++)
            {
                var key = args[i] == "-o" ? "--out" : args[i];
                var valid = key switch {
                    "--region" => verb is "new" or "check" or "build" or "combine",
                    "--author" or "--template" => verb == "new",
                    "--host" => verb == "check",
                    "--target" or "--family" or "--snapshot" => verb is "check" or "build" or "combine",
                    "--out" or "--replace" => verb is "build" or "combine",
                    _ => false
                };
                if (!valid || flags.ContainsKey(key)) throw new ArgumentException("Unknown or duplicate option " + key);
                flags[key] = key is "--snapshot" or "--replace" ? "true" :
                    ++i < args.Length && !args[i].StartsWith('-') ? args[i] : throw new ArgumentException("Value required for " + key);
            }
            var required = Regions(flags.GetValueOrDefault("--region", "both"));
            if (verb == "new")
            {
                string kind = flags.GetValueOrDefault("--template", "cpp");
                if (kind is not ("cpp" or "c" or "camera" or "ui")) throw new ArgumentException("Unknown template.");
                var project = GuestWorkspace.CreateStarter(Path.GetFileNameWithoutExtension(file),
                    author: flags.GetValueOrDefault("--author"), speedCamera: kind == "camera",
                    uiWorkshop: kind == "ui", cGuest: kind == "c");
                project.Manifest["regions"] = JsonSerializer.SerializeToNode(required);
                Print(new { project = GuestWorkspace.CreateRecovered(project, file), regions = required });
                return 0;
            }
            if (verb == "extract")
            {
                Print(new { project = GuestWorkspace.CreateRecovered(Read(file, true), Path.GetFullPath(args[2])) });
                return 0;
            }
            if (verb == "sync")
            {
                var project = ProjectArchive.Load(file);
                var workspace = GuestWorkspace.Load(project, file);
                workspace.Save(project, file);
                Print(new { project = file });
                return 0;
            }

            bool packageInput = verb == "check" && Path.GetExtension(file).Equals(".sly3mod", StringComparison.OrdinalIgnoreCase);
            if (packageInput && flags.ContainsKey("--snapshot")) throw new ArgumentException("--snapshot requires a project.");
            string? name = flags.GetValueOrDefault("--target");
            bool all = string.Equals(name, "all", StringComparison.OrdinalIgnoreCase);
            var target = name == null || all ? null : Target(name);
            var targets = all ? Backends : null;
            string? host = flags.GetValueOrDefault("--host");
            if (host != null && (host != Baseline || target == null))
                throw new ArgumentException($"Use --host {Baseline} with one named --target.");
            if (inspect && packageInput && GuestCompatibility.InspectLegacy(file) is { } legacy)
            {
                if (host != null || flags.ContainsKey("--family"))
                    throw new ArgumentException("Legacy metadata cannot verify a v3 guest host or family.");
                if (flags.ContainsKey("--region") && required.Except(legacy.Regions).Any())
                    throw new InvalidDataException("Requested regions are not explicitly declared by this legacy package.");
                Print(new { legacy.Id, legacy.Regions, capabilities = legacy, requestedTarget = target?.Name ?? (all ? "all" : null),
                    runtimeTested = false, notes = new string?[] {
                        "Metadata only. Files and scripts have not been validated. Device support is unknown.",
                        legacy.LevelDesignVersion != null ? "Requires a game build that loads standalone custom levels." : null,
                        legacy.LevelDesignAtmosphere ? "The environment applies to the custom level only. Check support for its atmosphere file." : null,
                        legacy.NativeAtmosphereRecords.Length != 0 ? "Check environment support and matching world records for the declared editions." : null,
                        legacy.PlatformFiles.Length == 0 ? null :
                            "Platform-specific file names detected. Verify the file formats, processor and graphics backend on the device."
                    }.Where(note => note != null) });
                return 0;
            }
            if (host != null && target is { BaselineGuestHost: false })
                throw new NotSupportedException($"SafeHouse {Baseline} has no v3 guest host for {target.Name}. {target.Requirement}");
            if (verb == "combine" && !flags.ContainsKey("--out")) throw new ArgumentException("Combine requires -o <mod.sly3mod>.");
            var snapshot = flags.ContainsKey("--snapshot");
            using var stop = new CancellationTokenSource();
            Console.CancelKeyPress += (_, e) => { e.Cancel = true; stop.Cancel(); };
            var temp = Directory.CreateTempSubdirectory("slyforge-portable-");
            try
            {
                Build? build = null;
                GuestLibrary.Info info;
                if (packageInput)
                {
                    info = GuestLibrary.Inspect(file);
                }
                else
                {
                    Task<Build> CompileAt(ProjectArchive p, string dir) => Compile(p, Path.Combine(temp.FullName, dir), stop.Token);
                    var source = Read(file, snapshot);
                    build = await CompileAt(source, "source");
                    if (verb == "combine")
                    {
                        var secondSource = Read(Path.GetFullPath(args[2]), snapshot);
                        var other = await CompileAt(secondSource, "other");
                        if (build.Info.Regions is not ["Europe"] || other.Info.Regions is not ["USA"])
                            throw new InvalidDataException("Supply a PAL project followed by a USA project.");
                        // Compare the author's permissions before normalizing the two
                        // editor-managed atmosphere grants for inventory comparison.
                        if ((build.Info.Atmospheres.Length != 0 || other.Info.Atmospheres.Length != 0) &&
                            !JsonNode.DeepEquals(JsonNode.Parse(source.ReadText(GuestWorkspace.Manifest))?["permissions"],
                                JsonNode.Parse(secondSource.ReadText(GuestWorkspace.Manifest))?["permissions"]))
                            throw new InvalidDataException("The projects request different guest permissions.");
                        ComparePayload(build, other);
                        foreach (var (entry, bytes) in secondSource.Entries)
                            if (entry.StartsWith(GuestAtmosphere.Root + "USA/", StringComparison.Ordinal)) source.Entries.Add(entry, bytes);
                        if (other.Info.LevelParts.Length > 0)
                        {
                            // Both source archives have passed Collect. Only replace the
                            // USA subtree in the in-memory copy, including empty placeholders.
                            const string prefix = GuestLevelParts.Root + "USA/";
                            foreach (var entry in source.Entries.Keys.Where(n => n.StartsWith(prefix, StringComparison.Ordinal)).ToArray())
                                source.Entries.Remove(entry);
                            foreach (var (entry, bytes) in secondSource.Entries)
                                if (entry.StartsWith(prefix, StringComparison.Ordinal)) source.Entries.Add(entry, bytes);
                        }
                        source.Manifest["regions"] = new JsonArray("Europe", "USA");
                        var combined = await CompileAt(source, "both");
                        ComparePayload(build, combined);
                        if (combined.Info.Regions is not ["Europe", "USA"])
                            throw new InvalidDataException("The merged project requires a single region.");
                        VerifyEdition(build, combined, "Europe");
                        VerifyEdition(other, combined, "USA");
                        build = combined;
                    }
                    info = build.Info;
                }
                var family = info.Kind switch { "coupe" => "vehicle", "jetpack" => "ability", _ => "standalone" };
                if (flags.TryGetValue("--family", out var requested) && family != requested)
                    throw new InvalidDataException($"Expected {requested}, got {family}.");
                if (flags.ContainsKey("--region") && required.Except(info.Regions).Any())
                    throw new InvalidDataException("Effective package regions: " + string.Join(", ", info.Regions));
                stop.Token.ThrowIfCancellationRequested();
                var package = verb is "build" or "combine" ? Publish(build!, flags.TryGetValue("--out", out var output)
                    ? Path.GetFullPath(output) : Path.Combine(Path.GetDirectoryName(file)!, "dist", info.Id + ".sly3mod"),
                    flags.ContainsKey("--replace")) : null;
                Print(new {
                    info.Id, info.Version, family, info.Abi, info.Regions, info.Permissions, info.Dependencies,
                    info.Digest, package, sha256 = build?.Result.Sha256, compiler = build == null ? null : GuestToolchain.Name,
                    levelParts = info.LevelParts.Length, info.LocalVehicleWorld, info.Launch, target, targets, host,
                    levelPartsByRegion = info.Regions.ToDictionary(region => region, region => info.LevelPartsFor(region).Length),
                    atmospheresByRegion = info.Regions.ToDictionary(region => region, region => info.AtmospheresFor(region).Select(a => a.Record)),
                    capabilities = GuestCompatibility.Describe(info), merged = verb == "combine", runtimeTested = false,
                    notes = new string?[] {
                        "A matching guest runtime, game build and approvals are required. No device has been tested.",
                        target?.Requirement,
                        all ? "Some platforms require an updated v3 host. Verify each device and game build separately." : null,
                        host != null ? $"Only the guest host selection in SafeHouse {Baseline} was checked." : null,
                        info.LevelParts.Length != 0 && info.Regions.Length == 2 ? "The launcher and game need regional level file support." : null,
                        info.Atmospheres.Length != 0 ? GuestAtmosphere.Summary(info.Atmospheres, (_, en) => en) : null,
                        info.Atmospheres.Length != 0 ? "Requires regional atmosphere support and approval for world.read and level.write." : null,
                        info.Regions.Length == 1 ? "Single-region package. Other editions are excluded." : null,
                        info.Dependencies.Length > 0 ? "Each dependency needs approval and matching region coverage." : null,
                        info.Abi == "behavior.1" ? "Check support for legacy behavior in this game build." : null
                    }.Where(note => note != null)
                });
                return 0;
            }
            finally { temp.Delete(true); }
        }
        catch (Exception ex) { Console.Error.WriteLine(ex.Message); return ex is ArgumentException ? 2 : 1; }
    }
}
