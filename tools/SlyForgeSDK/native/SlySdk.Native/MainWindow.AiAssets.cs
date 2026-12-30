using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Never serialize this record. Catalog paths, labels, project keys and the
    // browser's live objects stay on this side of the assistant boundary.
    private sealed record AiAssetRow(string Id, string Source, string Label, BrowserItem? Model,
        SceneItem? Item = null, bool Placeable = true, string? Edition = null, int? World = null, int? Oid = null)
    {
        private string[]? words;
        internal string[] Words => words ??= AiAssetWords(Label);
        private string[]? tags;
        internal string[] Tags => tags ??= Words.Where(aiAssetAliases.ContainsKey).Take(5).ToArray();
    }

    // Per-session aliases stay stable across filtering, sorting and pagination.
    // A previous page cannot accidentally address a different object after an edit.
    private readonly byte[] aiAssetKey = RandomNumberGenerator.GetBytes(32);
    private string AiAssetId(char kind, string localKey) => kind + Convert.ToHexString(
        HMACSHA256.HashData(aiAssetKey, Encoding.UTF8.GetBytes($"{projectSession}|{kind}|{localKey}")).AsSpan(0,8));

    private static readonly string[] aiAssetVocabulary =
    [
        "door deur deuren portone", "gate poort", "roof dak daken", "bridge brug", "canal kanaal gracht",
        "house huis huizen building gebouw", "wall muur muren", "window raam ramen", "stairs stair trap",
        "tower toren", "platform", "ramp helling", "column pillar zuil pilaar", "fence hek", "rail rails",
        "lamp light lantaarn lampen licht lantern", "beacon baken", "crate box kist kisten krat", "barrel vat ton",
        "tree boom bomen", "rock steen stone rots", "boat boot gondola gondel", "car auto voertuig vehicle coupe",
        "wheel wiel", "jetpack", "key sleutel", "lock slot", "coin munt", "flag vlag banner vaandel", "water", "guard bewaker",
        "vault kluis", "wood hout houten wooden", "street straat", "bench bank", "chair stoel", "dock kade pier",
        "sly cooper", "bentley", "murray", "doberman", "guru", "penelope", "carmelita", "dimitri",
        "jacket jas", "rig", "pose levelpose", "venice venetie venetië", "studio", "model"
    ];
    private static readonly Dictionary<string,string> aiAssetAliases = aiAssetVocabulary
        .Select(group => group.Split(' ')).SelectMany(words => words.Select(word => (word,tag:words[0])))
        .ToDictionary(pair => pair.word, pair => pair.tag, StringComparer.Ordinal);

    private static string[] AiAssetWords(string text) => Regex.Matches(text.ToLowerInvariant(), @"[\p{L}\p{Nd}]+")
        .Select(m => m.Value).Where(word => word.Length > 1 || char.IsDigit(word[0]))
        .Select(word => aiAssetAliases.GetValueOrDefault(word,word)).Distinct(StringComparer.Ordinal).ToArray();

    // Public tags are a closed vocabulary. In particular a file named after a
    // person, a folder or a free-form instruction never becomes a prompt.
    private JsonObject AiAssetInfo(AiAssetRow row)
    {
        var info = new JsonObject
        {
            ["id"] = row.Id, ["source"] = row.Source, ["placeable"] = row.Placeable,
            ["tags"] = JsonSerializer.SerializeToNode(row.Tags)
        };
        if (row.Item is { } item)
        {
            var p = item.Place;
            info["asset"] = AiAssetId('a',item.Asset);
            info["x"] = p.X;
            info["y"] = p.Y;
            info["z"] = p.Z;
            info["rotation"] = p.Rotation;
            info["scale"] = p.Scale;
        }
        if (row.Model is { FromProject:true } model && project is { } archive && !IsGuestProject)
            AiBuilderInfo(info,archive,model.Value);
        if (row.Edition != null) info["edition"] = row.Edition;
        if (row.World is int world) info["world"] = world;
        if (row.Oid is int oid) info["oid"] = oid;
        return info;
    }

    private static void AiBuilderInfo(JsonObject info,ProjectArchive archive,string asset)
    {
        if (!archive.Entries.TryGetValue(ModelBuilderSourcePath(asset),out var source)) return;
        // Avoid decoding large texture or mesh payloads in the chat's UI thread.
        // A model edit always validates the complete source and artifact again.
        info["builderSource"] = true;
        if (source.Length > 256*1024 || archive.Entries[asset].Length > 8*1024*1024) return;
        try
        {
            var doc = ModelBuilderDocument.Read(source);
            if (!string.Equals(doc.ArtifactSha256,ArtifactHash(archive.Entries[asset]),StringComparison.OrdinalIgnoreCase))
            {
                info.Remove("builderSource");
                return;
            }
            info["partCount"] = doc.Parts.Length;
            info["parts"] = JsonSerializer.SerializeToNode(doc.Parts.Take(4).Select(part => new {
                shape=part.ImportedMesh ? "mesh" : part.Shape.ToString().ToLowerInvariant(),color=part.Hex }));
        }
        catch (Exception issue) when (issue is not OutOfMemoryException)
        {
            info.Remove("builderSource");
        }
    }

    private IEnumerable<AiAssetRow> AiProjectModels()
    {
        if (project is not { } archive) yield break;
        foreach (var path in ProjectAssetPaths(archive,".glb").Distinct(StringComparer.Ordinal)
                     .Order(StringComparer.OrdinalIgnoreCase).ThenBy(path => path,StringComparer.Ordinal))
        {
            if (IsLinkedVehicleAsset(path) || !archive.Entries.ContainsKey(path)) continue;
            var label = Path.GetFileNameWithoutExtension(path);
            yield return new(AiAssetId('a',path),"project",label,new BrowserItem(label,path,FromProject:true));
        }
    }

    private IEnumerable<AiAssetRow> AiSceneObjects() =>
        scene.Where(item => !IsLinkedVehicleAsset(item.Asset)).Select(item =>
            new AiAssetRow(AiAssetId('o',item.Id),"scene",item.Name,null,item,Placeable:false));

    private void AiAssetContext(JsonObject context)
    {
        if (project == null || IsGuestProject && GuestShaders.Present(project)) return;
        var objects = AiSceneObjects();
        var target = current == "scene" ? objects.FirstOrDefault(row => row.Item == selected) : null;
        if (target != null) context["selectedObject"] = AiAssetInfo(target);
        var others = objects.Where(row => row.Item != target?.Item).Take(target == null ? 12 : 11).ToArray();
        if (others.Length != 0) context["sceneObjects"] = new JsonArray(others.Select(AiAssetInfo).ToArray());
        var models = AiProjectModels().Take(12).ToArray();
        if (models.Length != 0) context["assets"] = new JsonArray(models.Select(AiAssetInfo).ToArray());
        if (!IsGuestProject && activeInstallation is { Region: "Europe" or "USA" } game)
            context["gameCatalog"] = game.Region == "Europe" ? "PAL" : "USA";
    }

    // Keep only the matching browser index's lightweight, local metadata.
    // Never cache model bytes here. Each reviewed import reopens its source.
    private Game? aiMeshGame;
    private IReadOnlyList<LocalPalMeshes.Entry>? aiMeshIndex;
    private int aiMeshSession = -1;
    private AiAssetRow[] aiMeshRows = [];

    // Only the active game's own catalog, verified poses and world-matched PAL
    // mesh exports. Never enumerate Personal OBJ, arbitrary folders or user paths
    // supplied by the planner. Searching does not start the game or run an exporter.
    private IEnumerable<AiAssetRow> AiGameModels()
    {
        if (project == null || IsGuestProject || activeInstallation is not { Region: "Europe" or "USA" } game)
            yield break;
        var edition = game.Region == "Europe" ? "PAL" : "USA";
        var worlds = game.Worlds.DistinctBy(w => w.Code,StringComparer.OrdinalIgnoreCase)
            .ToDictionary(w => w.Code,w => w.Record,StringComparer.OrdinalIgnoreCase);
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        AiAssetRow Row(BrowserItem model,string world,int? oid)
        {
            string key = $"{game.ManifestPath}|{model.CatalogTarget}|{model.Value}";
            int? record = worlds.TryGetValue(world,out var number) ? number : null;
            return new(AiAssetId('g',key),"game",model.Label,model,Placeable:!IsPendingPose(model),
                Edition:edition,World:record,Oid:oid);
        }

        // Reuse a completed Studio index. For a cold browser the small trainer
        // index is enough to identify previously cached PAL and USA poses.
        SafeHouseCharacterIndex.Actor[] actors = [];
        if (characterIndexes.TryGetValue(game.ManifestPath,out var index) && index.IsCompletedSuccessfully)
            actors = index.Result;
        else if (game.Worlds.FirstOrDefault(w => w.Code == "i_trainer") is { } trainer)
        {
            try { actors = SafeHouseCharacterIndex.Read(game with { Worlds = [trainer] }); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or
                ArgumentException or InvalidOperationException or KeyNotFoundException or InvalidDataException)
            { /* Unavailable poses remain discoverable as pending. */ }
        }
        var available = new Dictionary<string,BrowserItem>(StringComparer.Ordinal);
        foreach (var actor in actors)
        {
            if (trainerModels.Any(rule => rule.Key == actor.Identity &&
                    (rule.Group != actor.Group || rule.Class != actor.ClassId))) continue;
            // Bentley's PAL catalog rig is only a jacket. Keep the pending
            // full pose separate until its verified cached GLB exists.
            if (actor.Identity != BentleyTrainer && characterSources.TryGetValue(actor.Identity,out var source) && ReferenceEquals(source,actor) &&
                characterCatalog.TryGetValue(actor.Identity,out var preview) && File.Exists(preview.Value))
                available.TryAdd(actor.Identity,preview);
            if (SafeHouseCharacterPreview.CachePath(characterCacheRoot,game,actor) is { } path && File.Exists(path))
                available[actor.Identity] = CharacterPose(game,actor,path);
        }
        foreach (var entry in GameMeshCatalog(game).Concat(available.Values))
        {
            if (entry.CatalogTarget is not { } target) continue;
            var parts = target.Split(':');
            if (parts.Length < 3 || !worlds.ContainsKey(parts[0]) || !int.TryParse(parts[2],out int oid)) continue;
            var model = IsPendingPose(entry) ? available.GetValueOrDefault(target,entry) : entry;
            if (seen.Add(model.Value)) yield return Row(model,parts[0],oid);
        }
        if (game.Region != "Europe") yield break;
        var linked = LinkedPalObjects(PalWorldCodes(game));
        if (aiMeshSession != projectSession || aiMeshGame != game || !ReferenceEquals(aiMeshIndex,palMeshFiles))
        {
            aiMeshRows = linked.Select(entry => Row(new BrowserItem(entry.Mesh.Label,entry.Mesh.Path),entry.World,null)).ToArray();
            aiMeshIndex = palMeshFiles;
            aiMeshGame = game;
            aiMeshSession = projectSession;
        }
        foreach (var row in aiMeshRows) yield return row;
    }

    private static IEnumerable<AiAssetRow> AiFindRows(IEnumerable<AiAssetRow> rows,string query,bool strict,bool localPrompt = false)
    {
        query = query.Trim();
        if (query.Length == 0) return strict ? [] : rows;
        var words = AiAssetWords(query).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (!strict && words.Count == 1 && words.First() is "project" or "game" or "scene")
            return rows.Where(row => words.Contains(row.Source));
        int Rank(AiAssetRow row)
        {
            // Only a prompt typed locally can match a private label. Remote lookups
            // and plan validation must not reveal names by guessing them.
            if (row.Id.Equals(query,StringComparison.Ordinal) || localPrompt && row.Label.Equals(query,StringComparison.OrdinalIgnoreCase)) return int.MaxValue;
            var terms = localPrompt ? row.Words : row.Tags;
            if (words.Count == 0) return 0;
            if (strict)
                return words.All(word => terms.Contains(word,StringComparer.Ordinal) || word == row.Source ||
                    row.Edition?.Equals(word,StringComparison.OrdinalIgnoreCase) == true ||
                    word == row.World?.ToString() || word == row.Oid?.ToString()) ? 1 : 0;
            int hits = terms.Count(words.Contains) * 4;
            if (row.World is int world && words.Contains(world.ToString())) hits++;
            if (row.Oid is int oid && words.Contains(oid.ToString())) hits+=2;
            if (words.Contains(row.Source) || row.Edition != null && words.Contains(row.Edition)) hits++;
            return hits;
        }
        return rows.Select(row => (row,score:Rank(row))).Where(r => r.score > 0)
            .OrderByDescending(r => r.score).ThenByDescending(r => r.row.Placeable).Select(r => r.row);
    }

    private (Game Game,int Session,object? Poses,object? Meshes,long Time,AiAssetRow[] Rows)? aiSearchCache;

    // Avoid re-reading the same trainer archive and checking every pose on
    // every page. This snapshot is for search only. Resolution for placement
    // always uses the current catalog and validates the selected source.
    private IEnumerable<AiAssetRow> AiSearchCatalog()
    {
        if (IsGuestProject || activeInstallation is not { } game) return [];
        var poses = characterIndexes.TryGetValue(game.ManifestPath,out var index) && index.IsCompletedSuccessfully
            ? index.Result : null;
        if (aiSearchCache is { } cache && cache.Game == game && cache.Session == projectSession &&
            ReferenceEquals(poses,cache.Poses) && ReferenceEquals(palMeshFiles,cache.Meshes) &&
            Environment.TickCount64 - cache.Time < 5000) return cache.Rows;
        var rows = AiGameModels().ToArray();
        aiSearchCache = (game,projectSession,poses,palMeshFiles,Environment.TickCount64,rows);
        return rows;
    }

    internal string AssistantSearchAssets(string query,int offset=0,int limit=16,bool localPrompt=false)
    {
        if (offset < 0 || limit is < 1 or > 16) throw AiInvalid();
        if (!CanReviewAi || project == null || IsGuestProject && GuestShaders.Present(project))
            return """{"total":0,"offset":0,"next":null,"items":[]}""";
        var rows = AiProjectModels().Concat(AiSceneObjects()).Concat(AiSearchCatalog());
        var results = AiFindRows(rows,query.Length > 4096 ? query[..4096] : query,strict:false,localPrompt:localPrompt).ToList();
        var items = results.Skip(offset).Take(limit).Select(AiAssetInfo).ToArray();
        int? next = offset < results.Count - items.Length ? offset + items.Length : null;
        var json = JsonSerializer.Serialize(new { total=results.Count,offset,next,items });
        if (Encoding.UTF8.GetByteCount(json) > 8192) throw AiInvalid();
        return json;
    }

    private AiAssetRow? AiResolveAsset(JsonElement action,bool sceneOnly)
    {
        bool byId = action.TryGetProperty(sceneOnly ? "object" : "asset",out var token);
        bool byQuery = action.TryGetProperty("query",out var query);
        if (!byId && !byQuery) return null;
        if (byId && byQuery) throw new JsonException();
        string key = (byId ? token : query).GetString()?.Trim() ?? "";
        if (key.Length is <1 or >96 || key.Any(c => !char.IsLetterOrDigit(c) && c is not (' ' or '-' or '_')))
            throw new JsonException();

        IEnumerable<AiAssetRow> rows = sceneOnly ? AiSceneObjects() :
            byId && key[0] == 'a' ? AiProjectModels() :
            byId && key[0] == 'g' ? AiGameModels() :
            byId ? [] : AiProjectModels().Concat(AiGameModels());
        var matches = (byId ? rows.Where(row => row.Id == key) : AiFindRows(rows,key,strict:true)).Take(2).ToArray();
        AiWorldRequire(matches.Length != 0,
            "Geen passend model of object. Zoek opnieuw in het huidige project of de actieve spelcatalogus.",
            "No matching model or object. Search the current project or active game catalog again.");
        AiWorldRequire(matches.Length == 1,
            "Meerdere resultaten. Gebruik het unieke ID van het gewenste model of scèneobject.",
            "Multiple matches. Use the exact ID of the intended model or scene object.");
        return matches[0];
    }

    private SceneItem AiSceneTarget(JsonElement action)
    {
        if (AiResolveAsset(action,sceneOnly:true)?.Item is { } item) return item;
        if (current == "scene" && selected != null && scene.Contains(selected) && !IsLinkedVehicleAsset(selected.Asset))
            return selected;
        throw new AiWorldIssue(T("Geef een scèneobject op of selecteer er één.", "Specify or select a scene object."));
    }

    // Displayed in the local review only. Never include these strings in context,
    // error guidance, tool responses or planner instructions.
    private static string AiAssetReviewLabel(string label) => new string(label.Where(c =>
        !char.IsControl(c) && char.GetUnicodeCategory(c) != System.Globalization.UnicodeCategory.Format).Take(80).ToArray());

    private SceneItem AiModelVariant(ProjectArchive draft,JsonElement action,out string review)
    {
        AiWorldKeys(action,"op","asset","query","edits","x","y","z","rotation","scale");
        if (AiResolveAsset(action,sceneOnly:false)?.Model is not { FromProject:true } model ||
            !draft.Entries.TryGetValue(ModelBuilderSourcePath(model.Value),out var source))
            throw new AiWorldIssue(T("Kies een projectmodel met Model Builder-bron.",
                "Choose a project model with a Model Builder source."));
        var doc = ModelBuilderDocument.Read(source);
        AiWorldRequire(string.Equals(doc.ArtifactSha256,ArtifactHash(draft.Entries[model.Value]),StringComparison.OrdinalIgnoreCase),
            "Het model verschilt van de bewerkbare bron. Controleer het in Model Builder.",
            "The model differs from its editable source. Check it in Model Builder.");
        var edits = action.GetProperty("edits");
        if (edits.GetArrayLength() is <1 or >24) throw new JsonException();
        var seen = new HashSet<int>();
        var details = new List<string> { T("Variant van ","Variant of ") + AiAssetReviewLabel(model.Label) };
        foreach (var edit in edits.EnumerateArray())
        {
            AiWorldKeys(edit,"part","position","rotation","size","color","material");
            int index=AiWorldInteger(edit.GetProperty("part"),1,doc.Parts.Length)-1;
            if (!seen.Add(index)) throw new JsonException();
            var original=doc.Parts[index];
            var changes=new List<string>();
            ModelBuilderPoint Read(string key,string label,ModelBuilderPoint previous,double min,double max)
            {
                if (!edit.TryGetProperty(key,out var v)) return previous;
                if (v.GetArrayLength() != 3) throw new JsonException();
                var p=new ModelBuilderPoint(AiWorldNumber(v[0],min,max),AiWorldNumber(v[1],min,max),AiWorldNumber(v[2],min,max));
                if (p != previous) changes.Add(FormattableString.Invariant(
                    $"{label} ({previous.X}, {previous.Y}, {previous.Z}) → ({p.X}, {p.Y}, {p.Z})"));
                return p;
            }
            var color=original.Hex;
            if (edit.TryGetProperty("color",out var field))
            {
                color=field.GetString()?.ToUpperInvariant() ?? throw new JsonException();
                _=ModelBuilderDocument.ReadColor(color);
                if (!string.Equals(color,original.Hex,StringComparison.OrdinalIgnoreCase))
                    changes.Add($"{original.Hex} → {color}");
            }
            doc.Parts[index]=original with
            {
                Hex=color,
                Translation=Read("position",T("Positie","Position"),original.Translation,-10000,10000),
                Scale=Read("size",T("Afmetingen","Size"),original.Scale,.001,1000),
                Rotation=Read("rotation",T("Draaiing","Rotation"),original.Rotation,-3600,3600)
            };
            if (edit.TryGetProperty("material",out var requested))
            {
                if (requested.GetString() is not { } material || !AiPartMaterials.Supports(material)) throw new JsonException();
                doc.Parts[index] = AiPartMaterials.Apply(doc.Parts[index], material, index);
                changes.Add(T("Textuur","Texture")+" · "+material);
            }
            if (changes.Count == 0) throw new JsonException();
            details.Add($"#{index+1} · {string.Join(" · ",changes)}");
        }
        review=string.Join("\n",details);
        // Preserve the document's pivots, UVs, textures, attachments and motions.
        // Only the fresh scene placement and its pair of new project keys change.
        return AiSceneModel(draft,doc);
    }

    private BrowserItem AiAssetForPlacement(ProjectArchive draft,JsonElement action,out string review)
    {
        var row = AiResolveAsset(action,sceneOnly:false);
        var model = row?.Model ?? AiWorldAsset() ?? throw new AiWorldIssue(T(
            "Geef een model-ID of zoeknaam op, of selecteer een projectmodel.",
            "Specify a model ID or search term, or select a project model."));
        AiWorldRequire(row?.Placeable != false,
            "Deze pose is nog niet beschikbaar. Laad het personage eerst in Spelmeshes.",
            "This pose is not ready. Load the character in Game meshes first.");
        try
        {
            if (model.FromProject)
            {
                RequirePortableAsset(model);
                var glb = draft.Entries[model.Value];
                if (!shapes.ContainsKey(model.Value)) _ = GltfModels.Read(glb);
                review = T("Projectmodel plaatsen","Place project model") + " · " + AiAssetReviewLabel(model.Label);
                return model;
            }
            if (GuestWorkspace.IsGuest(draft) || row?.Source != "game" || IsPendingPose(model) ||
                new FileInfo(model.Value).Length is <=0 or >SafeHouseWorldMeshes.MaxGlbBytes) throw new InvalidDataException();
            // The browser's OBJ reader caches a selected model. Keep speculative
            // reads detached and use the exact same conversion and validation.
            var data = IsPalObj(model) ? GltfStaticMeshExport.Write(LocalPalMeshes.Read(model.Value),"Studio mesh")
                                      : ReadPortableModel(model);
            if (data.Length > SafeHouseWorldMeshes.MaxGlbBytes) throw new InvalidDataException();
            _ = GltfModels.Read(data);
            string stem = $"assets/models/Studio-{row.Edition}-{ArtifactHash(data)[..16]}";
            string asset = stem + ".glb";
            int suffix = 1;
            var occupied = draft.Entries.Keys.ToHashSet(StringComparer.OrdinalIgnoreCase);
            while (occupied.Contains(ModelBuilderSourcePath(asset)) || occupied.Contains(asset) &&
                   (!draft.Entries.TryGetValue(asset,out var other) || !other.AsSpan().SequenceEqual(data)))
                asset = $"{stem}-{++suffix}.glb";
            draft.Entries.TryAdd(asset,data);
            review = T("Spelmodel lokaal kopiëren en plaatsen. Deel geen spelbestanden.",
                       "Copy and place game model locally. Do not share game files.") +
                $" · {row.Edition} · {AiAssetReviewLabel(model.Label)}";
            return new BrowserItem(model.Label,asset,FromProject:true);
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            throw new AiWorldIssue(T("Studio kan dit model niet veilig openen. Controleer het in de assetbrowser.",
                "Studio cannot open this model safely. Check it in the asset browser."));
        }
    }
}
