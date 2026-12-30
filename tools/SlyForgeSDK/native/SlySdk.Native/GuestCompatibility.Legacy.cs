using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static partial class GuestLibrary
{
    // Use the same local-only, regular-file and link checks as the guest reader.
    internal static byte[] CompatibilityArchive(string path) => ReadFile(LocalPath(path), 32 * MiB);
}

internal static partial class GuestCompatibility
{
    // Read-only inventory for legacy releases. No import, extraction, grant or script evaluation.
    // The returned report never represents a validated package or a successful runtime test.
    internal static Report Inspect(string path) => InspectLegacy(path) ?? Describe(GuestLibrary.Inspect(path));

    // Filename evidence only. A DLL may be managed, and a shared library's
    // extension does not establish a CPU or OS. Never inspect executable bytes.
    private static string? PlatformFormat(string path) => Path.GetExtension(path).ToLowerInvariant() switch {
        ".dll" or ".exe" => "PE or .NET",
        ".so" => "Shared library",
        ".dylib" or ".bundle" => "Apple dynamic library or bundle",
        ".apk" or ".aar" or ".dex" => "Android",
        ".nro" or ".nso" => "Switch",
        ".metal" or ".metallib" => "Metal",
        ".glsl" or ".frag" or ".vert" or ".comp" => "GLSL",
        ".spv" => "SPIR-V",
        ".hlsl" or ".dxbc" or ".dxil" or ".cso" => "HLSL or Direct3D",
        ".wgsl" => "WGSL",
        _ => null
    };

    private static void Require(bool ok, string error = "Unsupported legacy package metadata.")
    {
        if (!ok) throw new InvalidDataException(error);
    }

    // Bound the central directory before asking ZipArchive to materialize the entries.
    // Only ordinary single-disk archives without comments or ZIP64 are surveyed.
    private static int DirectoryCount(byte[] data)
    {
        int U16(int n) => BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(n));
        uint U32(int n) => BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(n));
        int end = data.Length - 22;
        Require(end >= 0 && U32(end) == 0x06054b50 && U32(end + 4) == 0 && U16(end + 20) == 0);
        int count = U16(end + 10);
        Require(count is >= 1 and <= 4096 && count == U16(end + 8) &&
            U32(end + 12) <= 2 * 1024 * 1024 && U32(end + 16) <= end &&
            U32(end + 12) == end - U32(end + 16));
        int central = (int)U32(end + 16), row = central;
        for (int i = 0; i < count; i++)
        {
            Require(row <= end - 46 && U32(row) == 0x02014b50 && U32(row + 42) < central);
            int length = U16(row + 28), local = (int)U32(row + 42);
            int method = U16(row + 10);
            // Studio uses Deflate Fastest. Only Deflate can carry compression
            // option bits 1 and 2, alongside data descriptors and UTF-8 names.
            int allowedFlags = method == 8 ? 0x080e : 0x0808;
            Require(length is > 0 and <= 512 && length <= end - row - 46 && length <= central - local - 30 &&
                U32(local) == 0x04034b50 && U16(local + 26) == length && U16(row + 34) == 0 &&
                (U16(row + 8) & ~allowedFlags) == 0 && method is 0 or 8 &&
                U32(row + 8) == U32(local + 6) &&
                data.AsSpan(row + 46, length).SequenceEqual(data.AsSpan(local + 30, length)) &&
                U32(row + 20) <= central - local - 30 - length - U16(local + 28) &&
                U32(row + 24) != uint.MaxValue);
            row += 46 + length + U16(row + 30) + U16(row + 32);
        }
        Require(row == end);
        return count;
    }

    // Return null only for genuine v3 metadata. The caller must then run the
    // normal guest validator, including all file checks and the WASM preflight.
    internal static Report? InspectLegacy(string path)
    {
        Require(Path.GetExtension(path).Equals(".sly3mod", StringComparison.OrdinalIgnoreCase),
            "Choose a .sly3mod package.");
        var data = GuestLibrary.CompatibilityArchive(path);
        int count = DirectoryCount(data);
        using var zip = new ZipArchive(new MemoryStream(data, false), ZipArchiveMode.Read, false, new UTF8Encoding(false, true));
        Require(zip.Entries.Count == count);
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var files = new List<string>();
        foreach (var item in zip.Entries)
        {
            bool directory = item.FullName.EndsWith('/');
            string name = directory ? item.FullName[..^1] : item.FullName;
            ProjectArchive.ValidatePath(name);
            uint type = (uint)item.ExternalAttributes >> 28;
            Require(names.Add(name) && (item.ExternalAttributes & (int)FileAttributes.ReparsePoint) == 0 &&
                (directory ? type is 0 or 4 : type is 0 or 8), "Ambiguous or linked archive entry.");
            if (!directory) files.Add(name);
        }

        var bytes = GuestBehavior.Read(zip, "mod.json", 65536);
        uint crc = uint.MaxValue;
        foreach (var b in bytes)
        {
            crc ^= b;
            for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0);
        }
        Require(~crc == zip.GetEntry("mod.json")!.Crc32, "Corrupt mod.json.");
        var doc = GuestLibrary.Object(bytes);
        Require(doc["format"]?.GetValue<string>() == "safehouse-mod");
        int version = doc["format_version"]?.GetValue<int>() ?? 0;
        if (version == 3) return null;
        Require(version is 1 or 2, "Unsupported SafeHouse manifest version.");
        string id = doc["id"]?.GetValue<string>() ?? "";
        string? game = doc["game"]?.GetValue<string>();
        Require(Regex.IsMatch(id, @"\A[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,63}\z") && game is null or "" or "sly3");
        Require(!doc.ContainsKey("levelParts") && !doc.ContainsKey("launch") && !doc.ContainsKey("atmospheres") &&
            !files.Any(n => n.EndsWith(".wasm", StringComparison.OrdinalIgnoreCase) ||
                            n.StartsWith("binaries/", StringComparison.OrdinalIgnoreCase)),
            "A legacy package cannot declare a WebAssembly guest or guest-specific fields.");
        if (version == 2)
            Require(game == "sly3" && doc["runtime"] is JsonObject { Count: 2 } runtime &&
                runtime["api"]?.GetValue<int>() == 1 && runtime["entry"]?.GetValue<string>() == "scripts/main.lua" &&
                zip.GetEntry("scripts/main.lua")?.Length is > 0 and <= 65536, "Expected Sly 3 Lua API 1 and scripts/main.lua.");
        else Require(!doc.ContainsKey("runtime") && !names.Contains("scripts/main.lua"));
        string[] regions = doc["regions"]?.Deserialize<string[]>() ?? [];
        Require(regions.Distinct().Count() == regions.Length && regions.All(r => r is "Europe" or "USA" or "Japan" or "Korea"));
        int? format = doc["files_format"]?.GetValue<int>();
        Require(format is null or >= 0);
        var overlays = files.Where(n => n.StartsWith("files/", StringComparison.OrdinalIgnoreCase)).ToArray();
        // A generated level owns its environment, including on both editions.
        // Its sidecar must never be reported as a change to the campaign.
        const string levels = "files/SlyForge/Levels/";
        if (doc.ContainsKey("level_design"))
        {
            string level = levels + id + "/LevelDesign.json";
            string environment = levels + id + "/atmosphere.json";
            Require(version == 1 && game == "sly3" && doc.Count == 11 &&
                doc["level_design"]?.GetValue<int>() == 1 && doc["category"]?.GetValue<string>() == "world" &&
                regions.Length == 2 && regions.Contains("Europe") && regions.Contains("USA") &&
                new[] { "author", "name", "version", "description" }.All(key => doc[key]?.GetValue<string>() != null) &&
                data.Length <= 1024 * 1024 && count is 2 or 3 && files.Count == count &&
                zip.GetEntry(level)?.Length is > 0 and <= 65536 &&
                (count == 2 || zip.GetEntry(environment)?.Length is > 0 and <= GuestAtmosphere.AtmosphereLimit),
                "Expected a v1 custom level for PAL and USA with one LevelDesign.json and optional atmosphere.json.");
            return new Report(id, version, regions) {
                Game = game, LevelDesignVersion = 1, LevelDesignAtmosphere = count == 3
            };
        }
        Require(!overlays.Any(n => n.StartsWith(levels, StringComparison.OrdinalIgnoreCase) ||
            n.StartsWith("files/Regional/", StringComparison.OrdinalIgnoreCase)),
            "Unexpected custom level or regional guest files in a legacy overlay.");
        var records = new List<int>();
        foreach (var name in overlays.Where(n => n.StartsWith("files/levels/", StringComparison.OrdinalIgnoreCase) &&
            n.EndsWith("/atmosphere.json", StringComparison.OrdinalIgnoreCase)))
        {
            var profile = Regex.Match(name, @"\Afiles/levels/([0-9]|[1-3][0-9])/atmosphere\.json\z");
            Require(profile.Success && zip.GetEntry(name)?.Length is > 0 and <= GuestAtmosphere.AtmosphereLimit,
                "Expected a native atmosphere for a world record from 0 to 39.");
            records.Add(int.Parse(profile.Groups[1].Value, System.Globalization.CultureInfo.InvariantCulture));
        }
        return new Report(id, version, regions) {
            Game = game, FilesFormat = format,
            NativeAtmosphereRecords = records.Order().ToArray(),
            WorldFiles = overlays.Count(n => n.StartsWith("files/Worlds/", StringComparison.OrdinalIgnoreCase)),
            WorldReferences = doc["worlds"]?.AsArray().Count ?? 0,
            PlatformFiles = overlays.GroupBy(PlatformFormat).Where(g => g.Key != null)
                .OrderBy(g => g.Key, StringComparer.Ordinal)
                .Select(g => new PlatformFileGroup(g.Key!, g.Count(), g.Take(3).ToArray())).ToArray(),
            Dependencies = doc["dependencies"]?.AsArray().Count ?? 0,
            AudioFiles = overlays.Count(n => Path.GetExtension(n).ToLowerInvariant() is
                ".wav" or ".ogg" or ".opus" or ".mp3" or ".flac" or ".pcm" or ".vag"),
            ShaderFiles = overlays.Count(n => Path.GetExtension(n).ToLowerInvariant() is
                ".glsl" or ".hlsl" or ".spv" or ".frag" or ".vert" or ".comp" or ".wgsl" or ".metal" or
                ".metallib" or ".dxbc" or ".dxil" or ".cso")
        };
    }
}
