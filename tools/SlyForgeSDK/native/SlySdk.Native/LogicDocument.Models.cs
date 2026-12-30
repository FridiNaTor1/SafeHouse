using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal sealed partial class LogicDocument
{
    // Immutable sidecars are shared by undo snapshots. Only the validated GLB
    // under files/assets/mod is part of the guest manifest.
    private sealed record Source(byte[] Data, string Digest, string ModelHash, bool Game);
    private Dictionary<string, Source> modelSources = new(StringComparer.Ordinal);
    private const int SourceLimit = 48 * 1024 * 1024;
    private static string SourcePath(string asset) =>
        "editor/logic-models/" + Path.GetFileNameWithoutExtension(asset) + ".json";

    private IEnumerable<KeyValuePair<string, Source>> ActiveSources() =>
        modelSources.Where(pair => Assets.ContainsKey(pair.Key));
    internal long ModelSourceBytes => ActiveSources().Sum(p => (long)p.Value.Data.Length);
    internal bool HasGameModels => ActiveSources().Any(p => p.Value.Game);
    internal bool FromGame(string path) => modelSources.GetValueOrDefault(path)?.Game == true;

    internal void DiscardModel(string path)
    {
        if (Objects.Any(o => o.Asset == path)) return;
        Assets.Remove(path);
        modelSources.Remove(path);
    }

    internal void StoreModelSource(string path, ModelBuilderDocument model, bool game, bool nl)
    {
        string hash = GuestWorkspace.Hash(Assets[path]);
        var data = (model with { ArtifactSha256 = hash }).Encode();
        modelSources[path] = new(data, GuestWorkspace.Hash(data), hash, game);
        if (ModelSourceBytes > SourceLimit) throw new InvalidDataException(nl
            ? "Gebruik samen maximaal 48 MiB aan bewerkbare modelbronnen."
            : "Keep editable model sources within 48 MiB in total.");
    }

    internal ModelBuilderDocument EditableModel(LogicObject item, bool nl)
    {
        var glb = Assets[item.Asset];
        if (!modelSources.TryGetValue(item.Asset, out var stored))
            return StudioGeometry.Read(glb, item.Name, null);
        var source = ModelBuilderDocument.Read(stored.Data);
        if (source.ArtifactSha256 != GuestWorkspace.Hash(glb) || !glb.AsSpan().SequenceEqual(source.BuildGlb()))
            throw new InvalidDataException(nl ? "Deze modelbron hoort niet bij het opgeslagen model."
                : "This source does not match the saved model.");
        return source;
    }

    private void WriteModelIndex(JsonObject root)
    {
        var index = new JsonObject();
        foreach (var (asset, source) in ActiveSources().OrderBy(p => p.Key, StringComparer.Ordinal))
        {
            if (source.ModelHash != root["AssetHashes"]![asset]!.GetValue<string>()) continue;
            index[asset] = (source.Game ? "game:" : "own:") + source.Digest;
        }
        if (index.Count > 0) root["ModelSources"] = index;
    }

    private void ReadModelIndex(JsonNode? node, IReadOnlyDictionary<string, byte[]> entries, bool nl)
    {
        if (node == null) return;
        if (node is not JsonObject index || index.Count > Assets.Count) throw new JsonException();
        foreach (var (asset, digest) in index)
        {
            var id = digest?.GetValue<string>() ?? throw new JsonException();
            bool game = id.StartsWith("game:", StringComparison.Ordinal);
            if (!Assets.TryGetValue(asset, out var glb) || !entries.TryGetValue(SourcePath(asset), out var data) ||
                data.Length is 0 or > 24 * 1024 * 1024 || ModelSourceBytes + data.Length > SourceLimit ||
                id != (game ? "game:" : "own:") + GuestWorkspace.Hash(data))
                throw new InvalidDataException(nl ? "Een bewerkbare modelbron ontbreekt of is gewijzigd."
                    : "An editable model source is missing or changed.");
            modelSources.Add(asset, new(data.ToArray(), GuestWorkspace.Hash(data), GuestWorkspace.Hash(glb), game));
        }
    }

    internal void SaveModelSources(ProjectArchive archive)
    {
        foreach (var (asset, source) in ActiveSources())
            if (source.ModelHash == GuestWorkspace.Hash(Assets[asset]))
                archive.Entries[SourcePath(asset)] = source.Data.ToArray();
    }
}
