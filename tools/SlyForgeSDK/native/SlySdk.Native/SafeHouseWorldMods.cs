using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class SafeHouseWorldMods
{
    internal sealed record Draft(string Region, int Record, SafeHouseWorldEditing.Move? Move = null, SafeHouseWorldMeshes.Draft? Mesh = null);

    // Match project, cover and guest exports. A later export of the same
    // environment from the other edition must not change its package hash.
    private static Stream OpenEntry(ZipArchive package, string path, CompressionLevel compression = CompressionLevel.Fastest)
    {
        var entry = package.CreateEntry(path, compression);
        entry.LastWriteTime = new DateTimeOffset(1980, 1, 1, 0, 0, 0, TimeSpan.Zero);
        return entry.Open();
    }

    internal static async Task Build(SafeHouseInstallations.Installation game, IReadOnlyList<Draft> drafts,
        JsonObject metadata, IReadOnlyDictionary<string, byte[]> replacements, string destination,
        CancellationToken cancellationToken = default, byte[]? cover = null,
        IReadOnlyList<SafeHouseSpliceScripts.Draft>? scripts = null, IReadOnlyDictionary<string, byte[]>? assetEntries = null,
        IReadOnlyList<SafeHouseNativeWorldProject.Snapshot>? nativeWorlds = null, bool? shareAtmosphere = null)
    {
        scripts ??= [];
        nativeWorlds ??= [];
        if (metadata["regions"] is JsonArray { Count: > 0 } supported &&
            !supported.Any(region => string.Equals(region?.ToString(), game.Region, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException("Choose the original game edition supported by this project.");
        var gameplayFiles = SafeHouseGadgetTuning.PackageEntries(assetEntries)
            .Concat(SafeHouseNativeWorldProject.AtmospherePackageEntries(game, assetEntries))
            .Concat(SafeHouseGadgetDefinitions.PackageEntries(assetEntries, metadata))
            .Concat(SafeHousePlayerModelMod.PackageEntries(assetEntries))
            .Concat(SafeHouseVehicleAppearance.PackageEntries(assetEntries, metadata)).ToArray();
        if ((drafts.Count == 0 && scripts.Count == 0 && nativeWorlds.Count == 0 && gameplayFiles.Length == 0) || drafts.Any(draft =>
                !string.Equals(draft.Region, game.Region, StringComparison.OrdinalIgnoreCase)
                || (draft.Move is null) == (draft.Mesh is null)))
            throw new InvalidDataException("The mod must contain supported edits for the active installation.");
        var saved = nativeWorlds.ToDictionary(snapshot => snapshot.World.Record);
        foreach (var script in scripts)
        {
            if (saved.TryGetValue(script.Origin.Record, out var snapshot) && snapshot.Parts.ContainsKey(script.Origin.PartPath))
                throw new InvalidDataException($"Both Map Editor and the SDK script workspace changed '{script.Origin.PartPath}'. Combine those changes in one editor before exporting.");
        }
        var sourceManifest = (JsonObject)metadata.DeepClone();
        // Preserve the established gadget / RC rules. Only a pure environment
        // overlay may use the common record table, never an object or texture.
        var standalone = drafts.Count == 0 && scripts.Count == 0 && nativeWorlds.Count == 0 && replacements.Count == 0;
        var shared = shareAtmosphere != false && standalone && gameplayFiles.Length > 0 &&
            gameplayFiles.All(file => file.Path.StartsWith("files/levels/", StringComparison.Ordinal) &&
                file.Path.EndsWith("/atmosphere.json", StringComparison.Ordinal)) &&
            SafeHouseNativeWorldProject.CanShareAtmosphere(game, metadata, assetEntries);
        if (shareAtmosphere == true && !shared)
            throw new InvalidDataException("The level environment changed. Check both editions before exporting.");
        var portable = shared || standalone && gameplayFiles.All(file =>
            file.Path.StartsWith("files/Gadgets/Definitions/", StringComparison.Ordinal)
            || file.Path is "files/vehicles.json" or "files/assets/models/vehicles/rc-custom.glb");
        if (!portable || metadata["regions"] is not JsonArray { Count: 2 } regions ||
            !regions.Select(value => value?.ToString()).Order(StringComparer.Ordinal).SequenceEqual(["Europe", "USA"]))
            sourceManifest["regions"] = new JsonArray(game.Region);
        var sourceOverlays = await Task.Run(() => SafeHouseSpliceScripts.PrepareOverlays(game, scripts, cancellationToken), cancellationToken)
            .ConfigureAwait(false);
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        var staging = destination + $".{Guid.NewGuid():N}.building";
        try
        {
            var manifest = SafeHouseTexturePack.CreateManifest(sourceManifest);
            SafeHouseModCover.SetManifest(manifest, cover);
            var worldSources = new SortedDictionary<int, JsonObject>();
            var patches = new List<(string Source, string Prefix)>();
            foreach (var group in drafts.GroupBy(draft => draft.Record))
            {
                var world = game.Worlds.SingleOrDefault(world => world.Record == group.Key)
                    ?? throw new InvalidDataException($"World {group.Key} is missing in {game.Region}.");
                var path = Path.Combine(session.FullName, $"world-{world.Record}.zip");
                var moves = group.Select(draft => draft.Move).OfType<SafeHouseWorldEditing.Move>().ToArray();
                var meshes = SafeHouseWorldMeshes.Resolve(group.Select(draft => draft.Mesh).OfType<SafeHouseWorldMeshes.Draft>(), assetEntries);
                saved.Remove(world.Record, out var seed);
                await SafeHouseWorldEditing.BuildOverlay(game, world, moves, path, cancellationToken, meshes: meshes, nativeProject: seed)
                    .ConfigureAwait(false);
                using (var original = ZipFile.OpenRead(path))
                using (var details = original.GetEntry("mod.json")!.Open())
                {
                    var nativeManifest = JsonNode.Parse(details)!.AsObject();
                    var format = nativeManifest["files_format"]?.GetValue<int>()
                        ?? throw new InvalidDataException("SafeHouse did not identify its native world format.");
                    foreach (var source in nativeManifest["worlds"]!.AsArray().OfType<JsonObject>())
                        RecordWorld(source, format);
                    if (seed is not null && seed.Parts.Keys.Any(part => original.GetEntry("files/" + part) is null))
                        throw new InvalidDataException($"SafeHouse did not preserve every Map Editor part in {world.Code}.");
                }
                patches.Add((path, $"files/Worlds/{world.Code}/"));
            }
            foreach (var script in sourceOverlays)
                RecordWorld(new JsonObject { ["record"] = script.Record, ["path"] = script.IndexPath, ["fnv64"] = script.WorldHash }, script.Format);
            foreach (var snapshot in nativeWorlds)
                RecordWorld(new JsonObject { ["record"] = snapshot.World.Record, ["path"] = snapshot.IndexPath,
                    ["fnv64"] = snapshot.WorldHash }, snapshot.Format);
            manifest["worlds"] = new JsonArray(worldSources.Values.Select(source => source.DeepClone()).ToArray());
            if (replacements.Count > 0)
            {
                var path = Path.Combine(session.FullName, "textures.zip");
                SafeHouseTexturePack.Save(path, sourceManifest, replacements);
                patches.Add((path, "files/Textures/"));
            }

            using (var stream = new FileStream(staging, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            using (var package = new ZipArchive(stream, ZipArchiveMode.Create))
            {
                using (var info = new StreamWriter(OpenEntry(package, "mod.json", CompressionLevel.Optimal), new UTF8Encoding(false)))
                    info.Write(manifest.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
                SafeHouseModCover.WriteEntry(package, cover);
                var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (var (source, prefix) in patches)
                {
                    using var input = ZipFile.OpenRead(source);
                    foreach (var file in input.Entries)
                    {
                        if (file.FullName.Equals("mod.json", StringComparison.OrdinalIgnoreCase)) continue;
                        if (!file.FullName.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)
                            || file.FullName.Contains('\\') || file.FullName.Contains(':')
                            || file.FullName.Split('/').Any(piece => piece is "." or ".." or "")
                            || !names.Add(file.FullName))
                            throw new InvalidDataException($"Unexpected or duplicate SafeHouse mod file: {file.FullName}");
                        using var data = file.Open();
                        using var target = OpenEntry(package, file.FullName);
                        await data.CopyToAsync(target, cancellationToken).ConfigureAwait(false);
                    }
                }
                foreach (var (path, bytes) in gameplayFiles)
                {
                    if (!names.Add(path)) throw new InvalidDataException($"Duplicate gameplay mod file: {path}");
                    using var target = OpenEntry(package, path);
                    await target.WriteAsync(bytes, cancellationToken).ConfigureAwait(false);
                }
                foreach (var script in sourceOverlays)
                {
                    var name = $"files/{script.PartPath}";
                    if (!names.Add(name)) throw new InvalidDataException($"Duplicate SafeHouse Splice part: {name}");
                    using var target = OpenEntry(package, name);
                    await target.WriteAsync(script.Bytes, cancellationToken).ConfigureAwait(false);
                }
                foreach (var snapshot in saved.Values)
                {
                    foreach (var (part, bytes) in snapshot.Parts)
                    {
                        var name = "files/" + part;
                        if (!names.Add(name)) throw new InvalidDataException($"Duplicate SafeHouse Map Editor part: {name}");
                        using var target = OpenEntry(package, name);
                        await target.WriteAsync(bytes, cancellationToken).ConfigureAwait(false);
                    }
                }
            }
            cancellationToken.ThrowIfCancellationRequested();
            File.Move(staging, destination, overwrite: true);

            void RecordWorld(JsonObject source, int format)
            {
                if (manifest["files_format"] is JsonNode previous && previous.GetValue<int>() != format)
                    throw new InvalidDataException("The selected worlds use different native formats.");
                manifest["files_format"] = format;
                var record = source["record"]!.GetValue<int>();
                if (worldSources.TryGetValue(record, out var current))
                {
                    if (current["path"]?.GetValue<string>() != source["path"]?.GetValue<string>()
                        || !string.Equals(current["fnv64"]?.GetValue<string>(), source["fnv64"]?.GetValue<string>(), StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException("The changes target different versions of the same original world.");
                }
                else worldSources.Add(record, source);
            }
        }
        finally
        {
            File.Delete(staging);
            SafeHousePlaytest.RemoveSession(session);
        }
    }
}
