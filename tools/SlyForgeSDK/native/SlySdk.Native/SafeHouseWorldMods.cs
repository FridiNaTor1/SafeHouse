using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class SafeHouseWorldMods
{
    internal sealed record Draft(string Region, int Record, SafeHouseWorldEditing.Move? Move = null, SafeHouseWorldMeshes.Draft? Mesh = null);

    internal static async Task Build(SafeHouseInstallations.Installation game, IReadOnlyList<Draft> drafts,
        JsonObject metadata, IReadOnlyDictionary<string, byte[]> replacements, string destination,
        CancellationToken cancellationToken = default, byte[]? cover = null,
        IReadOnlyList<SafeHouseSpliceScripts.Draft>? scripts = null, IReadOnlyDictionary<string, byte[]>? assetEntries = null,
        IReadOnlyList<SafeHouseNativeWorldProject.Snapshot>? nativeWorlds = null)
    {
        scripts ??= [];
        nativeWorlds ??= [];
        if ((drafts.Count == 0 && scripts.Count == 0 && nativeWorlds.Count == 0) || drafts.Any(draft =>
                !string.Equals(draft.Region, game.Region, StringComparison.OrdinalIgnoreCase)
                || (draft.Move is null) == (draft.Mesh is null)))
            throw new InvalidDataException("A world mod must contain edits for the active installation.");
        var saved = nativeWorlds.ToDictionary(snapshot => snapshot.World.Record);
        foreach (var script in scripts)
        {
            if (saved.TryGetValue(script.Origin.Record, out var snapshot) && snapshot.Parts.ContainsKey(script.Origin.PartPath))
                throw new InvalidDataException($"Both Map Editor and the SDK script workspace changed '{script.Origin.PartPath}'. Combine those changes in one editor before exporting.");
        }
        var sourceManifest = (JsonObject)metadata.DeepClone();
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
                using (var info = new StreamWriter(package.CreateEntry("mod.json").Open(), new UTF8Encoding(false)))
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
                        using var target = package.CreateEntry(file.FullName, CompressionLevel.Fastest).Open();
                        await data.CopyToAsync(target, cancellationToken).ConfigureAwait(false);
                    }
                }
                foreach (var script in sourceOverlays)
                {
                    var name = $"files/{script.PartPath}";
                    if (!names.Add(name)) throw new InvalidDataException($"Duplicate SafeHouse Splice part: {name}");
                    using var target = package.CreateEntry(name, CompressionLevel.Fastest).Open();
                    await target.WriteAsync(script.Bytes, cancellationToken).ConfigureAwait(false);
                }
                foreach (var snapshot in saved.Values)
                {
                    foreach (var (part, bytes) in snapshot.Parts)
                    {
                        var name = "files/" + part;
                        if (!names.Add(name)) throw new InvalidDataException($"Duplicate SafeHouse Map Editor part: {name}");
                        using var target = package.CreateEntry(name, CompressionLevel.Fastest).Open();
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
