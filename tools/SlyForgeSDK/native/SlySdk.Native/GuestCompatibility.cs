namespace SlySdk.Native;

// Describe package requirements independently of the host running Studio.
// Neither an architecture nor a platform can be inferred from a region tag.
internal static partial class GuestCompatibility
{
    internal sealed record PlatformFileGroup(string Format, int Count, string[] Examples)
    {
        public string Evidence => "filename-only";
    }

    internal sealed record Report(string Id, int ManifestVersion, string[] Regions)
    {
        public string Format => "safehouse-mod";
        public string? Game { get; init; }
        public string Inspection => ManifestVersion == 3 ? "validated-package" : "metadata-only";
        public bool DeviceTested => false;
        public string Runtime => ManifestVersion switch { 3 => "wasm", 2 => "lua", _ => LevelDesignVersion != null ? "level-design" : "overlay" };
        public bool Wasm => ManifestVersion == 3;
        public int? LuaApi => ManifestVersion == 2 ? 1 : null;
        public string? Abi { get; init; }
        public string? Behavior { get; init; }
        public string? Launch { get; init; }
        public bool LoadingMovie { get; init; }
        public string LevelParts { get; init; } = "none";
        public Dictionary<string, int> LevelPartsByRegion { get; init; } = [];
        public GuestAtmosphere.Entry[] Atmospheres { get; init; } = [];
        public int? LevelDesignVersion { get; init; }
        public bool LevelDesignAtmosphere { get; init; }
        public int[] NativeAtmosphereRecords { get; init; } = [];
        public string AtmosphereScope => LevelDesignAtmosphere ? "custom-level" :
            NativeAtmosphereRecords.Length != 0 ? "native-world" : Atmospheres.Length != 0 ? "regional-guest" : "none";
        public int? FilesFormat { get; init; }
        public int WorldFiles { get; init; }
        public int WorldReferences { get; init; }
        public string? LocalVehicleWorld { get; init; }
        public int AudioFiles { get; init; }
        public int ShaderFiles { get; init; }
        public PlatformFileGroup[] PlatformFiles { get; init; } = [];
        public bool AudioCommands { get; init; }
        public bool MaterialCommands { get; init; }
        public int Dependencies { get; init; }
        public string[] Requirements {
            get {
                var result = new List<string> { $"safehouse-mod/{ManifestVersion}", Runtime };
                if (Wasm) result.AddRange(["permission-grant", $"abi/{Abi}"]);
                if (LuaApi != null) result.Add($"lua-api/{LuaApi}");
                if (Behavior != null) result.Add("behavior/" + Behavior);
                if (Launch != null) result.Add("launch/" + Launch);
                if (LoadingMovie) result.Add("loading.m2v");
                if (LevelParts != "none") result.Add("levelParts/" + LevelParts);
                if (LevelDesignVersion != null) result.Add($"level-design/{LevelDesignVersion}");
                if (LevelDesignAtmosphere) result.Add("custom-level-atmosphere/v1");
                if (NativeAtmosphereRecords.Length != 0) result.Add("native-world-atmosphere/v1");
                if (Atmospheres.Length != 0) result.AddRange(["atmospheres/v1", "world.read", "level.write"]);
                if (FilesFormat > 0) result.Add($"files_format/{FilesFormat}");
                if (WorldFiles + WorldReferences + NativeAtmosphereRecords.Length + Atmospheres.Length > 0 ||
                    LocalVehicleWorld != null) result.Add("matching-world-data");
                if (AudioFiles != 0) result.Add("audio-files");
                if (ShaderFiles != 0) result.Add("shader-files");
                if (AudioCommands) result.Add("audio.write");
                if (MaterialCommands) result.Add("render.material.write");
                if (Dependencies != 0) result.Add("dependencies");
                return result.ToArray();
            }
        }
    }

    internal static Report Describe(GuestLibrary.Info info)
    {
        var kind = info.Kind == "hud" ? null : info.Kind;
        bool extended = info.Abi == "behavior.2";
        var files = info.Assets.Concat(GuestBehavior.Assets(kind, info.Id, extended));
        return new Report(info.Id, 3, info.Regions) {
            Game = "sly3", Abi = info.Abi, Behavior = GuestBehavior.Role(kind, extended),
            Launch = info.Launch, LoadingMovie = info.Assets.Contains(GuestLibrary.LoadingMovie),
            LevelParts = info.LevelParts.Length == 0 ? "none" : info.Regions.Length == 2 ? "dual" : "single",
            LevelPartsByRegion = info.Regions.ToDictionary(r => r, r => info.LevelPartsFor(r).Length),
            Atmospheres = info.Atmospheres,
            FilesFormat = info.LevelParts.FirstOrDefault()?.Format, WorldFiles = info.LevelParts.Length,
            WorldReferences = info.LevelParts.Select(p => (p.Region, p.Index)).Distinct().Count(),
            LocalVehicleWorld = info.LocalVehicleWorld, Dependencies = info.Dependencies.Length,
            AudioFiles = files.Count(n => n.EndsWith(".wav", StringComparison.Ordinal)),
            AudioCommands = info.Permissions.Contains("audio.write"),
            MaterialCommands = info.Permissions.Contains("render.material.write")
        };
    }

    internal static string Summary(GuestLibrary.Info info, bool dutch) => Summary(Describe(info), dutch);

    internal static string Summary(Report report, bool dutch)
    {
        string T(string nl, string en) => dutch ? nl : en;
        var items = new List<string> { $"SafeHouse v{report.ManifestVersion}", report.Runtime switch {
            "wasm" => $"WebAssembly · ABI {report.Abi}",
            "lua" => $"Lua API {report.LuaApi}",
            "level-design" => T($"Eigen level v{report.LevelDesignVersion}", $"Custom level v{report.LevelDesignVersion}"),
            _ => T("Bestandsmod", "File overlay")
        }};
        items.Add(report.Regions.Length == 0 ? T("Regio onbekend", "Region unspecified")
            : string.Join(" + ", report.Regions.Select(r => r == "Europe" ? "PAL" : r)));
        if (report.Behavior != null) items.Add(report.Behavior switch {
            "ability" => T("Vaardigheid", "Ability"), "vehicle" => T("Voertuig", "Vehicle"), _ => report.Behavior
        });
        if (report.Launch == "sea") items.Add(T("Start op zee", "Sea launch"));
        if (report.LoadingMovie) items.Add(T("Laadfilm", "Loading movie"));
        if (report.LevelParts == "dual") items.Add(T("Aparte levels per regio", "Separate level edits per region"));
        else if (report.WorldFiles + report.WorldReferences > 0) items.Add(T("Levelgegevens", "Level data"));
        if (report.Atmospheres.Length != 0) items.Add(GuestAtmosphere.Summary(report.Atmospheres, T));
        if (report.LevelDesignAtmosphere) items.Add(T("Eigen licht en omgeving", "Custom lighting and environment"));
        if (report.NativeAtmosphereRecords.Length != 0)
            items.Add(T("Omgeving voor spelwerelden ", "Environment for game worlds ") +
                string.Join(", ", report.NativeAtmosphereRecords));
        if (report.FilesFormat > 0) items.Add(T($"Extractie v{report.FilesFormat}", $"Extraction v{report.FilesFormat}"));
        if (report.LocalVehicleWorld != null) items.Add(T("Lokaal voertuig", "Local vehicle"));
        if (report.AudioFiles != 0 || report.AudioCommands) items.Add("Audio");
        if (report.ShaderFiles != 0) items.Add(T("Shaderbestanden", "Shader files"));
        if (report.PlatformFiles.Length != 0) items.Add(T("Controleer platformbestanden", "Check platform-specific files"));
        if (report.MaterialCommands) items.Add(T("Materiaalbewerking", "Material editing"));
        if (report.Dependencies != 0) items.Add(T("Andere mods vereist", "Other mods required"));
        var note = report.Wasm
            ? T("Vereist een geschikte gameversie en toestemming. Apparaat niet getest.",
                "Requires a compatible game build and approval. Device untested.")
            : T("Alleen pakketinformatie gelezen. Bestanden en apparaat niet getest.",
                "Metadata only. Files and device untested.");
        return string.Join(" · ", items) + "\n" + note;
    }

    internal static string HostAdvice(bool dutch) => dutch
        ? "Een v3-mod vereist een passende WebAssembly-host. Op Windows ARM64, macOS (Intel en Apple Silicon), Android, iOS en Switch is een nieuwere host dan 504bc81 nodig. Controleer de spelversie op het apparaat."
        : "A v3 mod needs a matching WebAssembly host. Windows ARM64, macOS (Intel and Apple Silicon), Android, iOS and Switch need a host newer than 504bc81. Check the game build on the device.";
}
