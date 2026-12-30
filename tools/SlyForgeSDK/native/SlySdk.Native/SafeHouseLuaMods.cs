using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using MoonSharp.Interpreter;

namespace SlySdk.Native;

internal static class SafeHouseLuaMods
{
    internal const string ProjectSource = "scripts/Runtime.lua";
    internal const string HelloWorldSource = """
        local Mod = {}

        -- SafeHouse calls this hook when the level is ready.
        function Mod.on_world_ready(context)
            if context.world ~= "dvd_menu" and context.world ~= "sampler_menu" then
                return "Hello world"
            end
        end

        return Mod

        """;
    private const string ArchiveSource = "scripts/main.lua";
    private const string ApiVersion = "sly3-lua-api:1";
    private static readonly UTF8Encoding Utf8 = new(false, true);

    internal static string StarterSource
    {
        get
        {
            using var stream = typeof(SafeHouseLuaMods).Assembly.GetManifestResourceStream("SlySdk.VeniceWatch.lua")
                ?? throw new InvalidDataException("The SDK sample VeniceWatch.lua is missing.");
            using var source = new StreamReader(stream, Utf8);
            return source.ReadToEnd();
        }
    }

    internal static async Task<SafeHouseLuaLibraries.SourceMap> Build(ProjectArchive project, SafeHouseInstallations.Installation? game,
        IReadOnlyList<SafeHouseWorldMods.Draft> drafts, IReadOnlyDictionary<string, byte[]> replacements,
        string destination, CancellationToken token = default, IReadOnlyList<SafeHouseSpliceScripts.Draft>? scripts = null,
        IReadOnlyList<SafeHouseNativeWorldProject.Snapshot>? nativeWorlds = null)
    {
        var source = project.ReadText(ProjectSource);
        var sourceBytes = Utf8.GetByteCount(source);
        if (sourceBytes is 0 or > SafeHouseLuaLibraries.SourceLimit)
            throw new InvalidDataException("Runtime.lua must contain between 1 byte and 64 KiB of Lua.");
        ValidateSource(source, ProjectSource);
        var libraries = ReadLibraries(project, sourceBytes);
        var bundle = SafeHouseLuaLibraries.Bundle(source, libraries);
        var script = Utf8.GetBytes(bundle.Source);
        if (script.Length > SafeHouseLuaLibraries.SourceLimit)
            throw new InvalidDataException("Runtime.lua and its libraries exceed the 64 KiB SafeHouse Lua package limit.");
        if (bundle.Map.HasLibraries) ValidateSource(bundle.Source, ArchiveSource);

        var manifest = SafeHouseTexturePack.CreateManifest(project.Manifest);
        var cover = SafeHouseModCover.ReadFrom(project);
        var target = Path.GetFullPath(destination);
        Directory.CreateDirectory(Path.GetDirectoryName(target)!);
        var staging = target + $".{Guid.NewGuid():N}.building";
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            string? baseArchive = null;
            scripts ??= SafeHouseSpliceScripts.Changed(project);
            var gadgetEdits = SafeHouseGadgetTuning.HasEdits(project);
            var customGadgetEdits = SafeHouseGadgetDefinitions.HasEdits(project);
            var playerModelEdit = SafeHousePlayerModelMod.HasEdits(project);
            var vehicle = SafeHouseVehicleAppearance.HasBinding(project);
            var atmosphere = SafeHouseNativeWorldProject.HasAtmosphere(project);
            if (atmosphere && (game == null || !project.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase)
                || !SafeHouseNativeWorldProject.HasAtmosphere(project, game)))
                throw new InvalidDataException("Select the game edition with the saved level environment.");
            if (nativeWorlds is null && SafeHouseNativeWorldProject.HasSaved(project))
            {
                if (game is null || !project.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
                    throw new InvalidDataException("Saved Map Editor changes require a matching SafeHouse installation.");
                nativeWorlds = SafeHouseNativeWorldProject.Read(project, game);
            }
            if (drafts.Count > 0 || scripts.Count > 0 || nativeWorlds is { Count: > 0 } || atmosphere || gadgetEdits || customGadgetEdits || playerModelEdit || vehicle)
            {
                if (game is null) throw new InvalidDataException("This mod requires matching Sly 3 game data.");
                if (gadgetEdits)
                    await SafeHousePlaytest.RequireCapability(game, SafeHouseGadgetTuning.VersionArgument, SafeHouseGadgetTuning.Version,
                        "Gadget tuning requires a compatible SafeHouse runtime.", token).ConfigureAwait(false);
                if (vehicle) await SafeHouseVehicleAppearance.RequireRuntime(game, project, token).ConfigureAwait(false);
                baseArchive = Path.Combine(session.FullName, "world.zip");
                await SafeHouseWorldMods.Build(game, drafts, manifest, replacements, baseArchive, token,
                    scripts: scripts, assetEntries: project.Entries, nativeWorlds: nativeWorlds).ConfigureAwait(false);
            }
            else if (replacements.Count > 0)
            {
                baseArchive = Path.Combine(session.FullName, "textures.zip");
                await Task.Run(() => SafeHouseTexturePack.Save(baseArchive, manifest, replacements), token).ConfigureAwait(false);
            }

            using var overlays = baseArchive is null ? null : ZipFile.OpenRead(baseArchive);
            if (overlays is not null)
            {
                using var details = overlays.GetEntry("mod.json")!.Open();
                manifest = JsonNode.Parse(details)!.AsObject();
            }
            manifest["format_version"] = 2;
            manifest["runtime"] = new JsonObject { ["api"] = 1, ["entry"] = ArchiveSource };
            SafeHouseModCover.SetManifest(manifest, cover);

            using (var stream = new FileStream(staging, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            using (var package = new ZipArchive(stream, ZipArchiveMode.Create))
            {
                await WriteEntry(package, "mod.json", Utf8.GetBytes(manifest.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n"), token);
                await WriteEntry(package, ArchiveSource, script, token);
                SafeHouseModCover.WriteEntry(package, cover);
                if (overlays is not null)
                {
                    foreach (var item in overlays.Entries.Where(entry => entry.FullName.StartsWith("files/", StringComparison.Ordinal)))
                    {
                        using var data = item.Open();
                        using var output = package.CreateEntry(item.FullName, CompressionLevel.Fastest).Open();
                        await data.CopyToAsync(output, token).ConfigureAwait(false);
                    }
                }
            }
            token.ThrowIfCancellationRequested();
            File.Move(staging, target, overwrite: true);
        }
        finally
        {
            File.Delete(staging);
            SafeHousePlaytest.RemoveSession(session);
        }
        return bundle.Map;
    }

    private static SafeHouseLuaLibraries.Module[] ReadLibraries(ProjectArchive project, int sourceBytes)
    {
        var entries = project.Entries.Where(entry => SafeHouseLuaLibraries.IsSource(entry.Key)).OrderBy(entry => entry.Key, StringComparer.Ordinal);
        var libraries = new List<SafeHouseLuaLibraries.Module>();
        var ids = new HashSet<string>(StringComparer.Ordinal);
        foreach (var (path, bytes) in entries)
        {
            sourceBytes += bytes.Length;
            if (sourceBytes > SafeHouseLuaLibraries.SourceLimit)
                throw new InvalidDataException("Runtime.lua and its libraries exceed the 64 KiB SafeHouse Lua package limit.");
            var name = SafeHouseLuaLibraries.IdFromPath(path);
            if (!ids.Add(name)) throw new InvalidDataException($"Duplicate Lua library '{name}'.");
            var body = project.ReadText(path);
            ValidateSource(body, path);
            libraries.Add(new SafeHouseLuaLibraries.Module(name, path, body));
        }
        return libraries.ToArray();
    }

    internal static void ValidateSource(string source, string path)
    {
        try { new Script(CoreModules.None).LoadString(source, null, path); }
        catch (SyntaxErrorException issue) { throw new InvalidDataException($"{path}: {issue.Message}", issue); }
    }

    internal static Task RequireRuntime(SafeHouseInstallations.Installation game, string unavailable, CancellationToken token = default) =>
        SafeHousePlaytest.RequireCapability(game, "--mod-api-version", ApiVersion, unavailable, token);

    internal static Task RequireDebugger(SafeHouseInstallations.Installation game, string unavailable, CancellationToken token) =>
        SafeHousePlaytest.RequireCapability(game, "--mod-lua-debug-version", "sly3-lua-debug:1", unavailable, token);

    private static async Task WriteEntry(ZipArchive package, string path, byte[] bytes, CancellationToken token)
    {
        using var output = package.CreateEntry(path, CompressionLevel.Fastest).Open();
        await output.WriteAsync(bytes, token).ConfigureAwait(false);
    }
}
