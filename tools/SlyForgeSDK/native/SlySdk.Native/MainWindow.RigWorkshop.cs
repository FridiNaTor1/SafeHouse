using System.IO;
using System.Windows;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using Choice = SlySdk.Native.RigSourcePicker.Choice;
using SourceGroup = SlySdk.Native.RigSourcePicker.Group;
using SourceItem = SlySdk.Native.RigSourcePicker.Item;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Workbenches own their model bytes and decide where to store the result.
    private (byte[] Data, int Clip)? EditRigAnimation(byte[] data, string label, int clip = -1, int node = -1)
    {
        PauseRigPlayback();
        return RigWorkshop.EditAnimation(this,data,label,settings.Language == "en",CreateSurfaceBrush,clip,node);
    }

    private bool WorkshopAsset(BrowserItem item) => item.Actor == null && !LinkedTile(item) &&
        (item.Value.EndsWith(".glb",StringComparison.OrdinalIgnoreCase) || IsGltf(item)) &&
        (item.FromProject ? project?.Entries.ContainsKey(item.Value) == true : File.Exists(item.Value));

    private long nativeMotionWorkshopTicket;
    private bool NativeCharacter(BrowserItem item) => !item.FromProject &&
        (BrowsingOriginalCharacters || BrowsingPalMeshes && item.Gallery?.Pose != null) && CharacterSource(item) != null;

    private sealed record RigSession(RigWorkshop Editor, Choice? Choice, BrowserItem? Asset, SourceItem[]? LocalFiles = null);

    // The global command always exposes the sources, even when the asset browser
    // has automatically selected its first tile. Context actions stay direct.
    private void OpenRigWorkshop()
    {
        PauseRigPlayback();
        nativeMotionWorkshopTicket++;
        if (ChooseRigSession(this, CurrentRigChoice()) is { } session) RunRigSession(session);
    }

    private Choice? CurrentRigChoice()
    {
        if (current == "scene" && selected is { } sceneModel && project?.Entries.ContainsKey(sceneModel.Asset) == true &&
            !IsLinkedVehicleAsset(sceneModel.Asset))
            return new(ProjectRigItem(sceneModel.Asset));
        if (current != "assets" || AssetTiles.SelectedItem is not BrowserItem tile || LinkedTile(tile)) return null;
        if (NativeCharacter(tile) && CharacterSource(tile) is { } actor && activeInstallation is { } game)
            return new(CharacterRigItem([actor], game), game, actor);
        if (tile.FromProject && WorkshopAsset(tile)) return new(ProjectRigItem(tile.Value));
        return WorkshopAsset(tile) || IsPalObj(tile)
            ? new(new(SourceGroup.Objects, tile.Label, tile.Source, tile.Value, Image:tile.Thumbnail)) : null;
    }

    private SourceItem ProjectRigItem(string path) => new(SourceGroup.Project, Path.GetFileNameWithoutExtension(path),
        path, path, Image:thumbnails.GetValueOrDefault(path), CopyOnly:CanEditModelBuilderAsset(path),
        ProjectBytes:project?.Entries.GetValueOrDefault(path));

    private SourceItem CharacterRigItem(Actor[] levels, Game? game = null)
    {
        var first = levels[0];
        int worlds = levels.Select(actor => actor.WorldRecord).Distinct().Count();
        var count = worlds == 1 ? first.World : $"{worlds} levels";
        // Never start a character extractor to populate a list row.
        var image = game == null ? null : ReadCachedCharacter(game, first)?.Thumbnail;
        if (image == null && game != null && game == activeInstallation && PreferCharacterCatalog(first) &&
            characterCatalog.TryGetValue(first.Identity, out var model))
            image = CharacterThumbnail(model.Value);
        return new(SourceGroup.Characters, CharacterName(first), $"{count}  ·  {first.ClassName}",
            $"{first.Group}/{first.ClassId}", levels, image);
    }

    private SourceItem[] ProjectRigItems() => project is { } archive
        ? ProjectAssetPaths(archive, ".glb").Where(path => !IsLinkedVehicleAsset(path))
            .Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.OrdinalIgnoreCase).Select(ProjectRigItem).ToArray()
        : [];

    private async Task<SourceItem[]> RigItems(SourceGroup group, Game? game)
    {
        if (group == SourceGroup.Project) return ProjectRigItems();
        if (group == SourceGroup.Characters)
        {
            if (game == null) return [];
            if (!characterIndexes.TryGetValue(game.ManifestPath, out var index) || index.IsFaulted || index.IsCanceled)
            {
                characterIndexes[game.ManifestPath] = index = Task.Run(() => SafeHouseCharacterIndex.Read(game));
                _ = RefreshWhenIndexed(index, game.ManifestPath);
            }
            var actors = await index;
            return actors.GroupBy(actor => (actor.Group, actor.ClassId))
                .Select(g => CharacterRigItem(g.OrderBy(a => a.World == "i_trainer" ? 0 : 1)
                    .ThenBy(a => a.World).ThenBy(a => a.GroupIndex).ThenBy(a => a.Oid).ToArray(), game))
                .OrderBy(row => row.Actors![0].ClassId switch { 0x34 => 0, 0x36 => 1, 0x35 => 2, _ => 3 })
                .ThenBy(row => row.Label, StringComparer.OrdinalIgnoreCase).ToArray();
        }
        // Index only filenames here. Read geometry when a model is opened.
        var directory = Path.Combine(AppContext.BaseDirectory, "Assets", "Models");
        var personal = PersonalObjModels();
        var palDirectory = game?.Region == "Europe" ? FindPalMeshDirectory() : null;
        var worlds = game == null ? null : PalWorldCodes(game);
        var sample = new SourceItem(SourceGroup.Objects, "Survey Jetpack",
            T("Voorbeeld · 4 onderdelen", "Sample · 4 parts"), "sample:survey");
        return await Task.Run(() =>
        {
            var items = new List<SourceItem>();
            foreach (var item in personal)
                items.Add(new(SourceGroup.Objects, item.Label, item.Source, item.Value));
            if (Directory.Exists(directory))
                foreach (var file in Directory.EnumerateFiles(directory, "*.glb").Order(StringComparer.OrdinalIgnoreCase))
                    items.Add(new(SourceGroup.Objects, Path.GetFileNameWithoutExtension(file).Replace('-', ' '), "SlyForge · GLB", file));
            if (!items.Any(item => item.Label.Equals(sample.Label, StringComparison.OrdinalIgnoreCase))) items.Add(sample);
            if (palDirectory != null && worlds != null)
            {
                var folder = Path.GetFileName(Path.TrimEndingDirectorySeparator(palDirectory));
                foreach (var mesh in LocalPalMeshes.Index(palDirectory))
                {
                    var world = mesh.World.Length == 0 ? folder : mesh.World;
                    if (worlds.Contains(world)) items.Add(new(SourceGroup.Objects, mesh.Label, $"PAL OBJ · {world}", mesh.Path));
                }
            }
            return items.ToArray();
        });
    }

    private RigSession? ChooseRigSession(Window owner, Choice? initial, SourceItem[]? files = null)
    {
        var picker = new RigSourcePicker(settings.Language == "en", installedGames, activeInstallation, initial,
            RigItems, PrepareRigSession, CharacterLookLabel, ProjectRigItems().Length > 0, files)
        {
            Owner = owner, Icon = Icon,
            CatalogChoice = (window, game) => OpenAnimationCatalog(window, game) is { } result
                ? new Choice(CharacterRigItem([result.Actor]), game, result.Actor, result.Offset) : null
        };
        if (MainWindow.WithAssistant(picker) != true || picker.Editor is not { } editor || picker.Result is not { } selectedModel) return null;
        var asset = selectedModel.Model.Source == SourceGroup.Project
            ? new BrowserItem(selectedModel.Model.Label, selectedModel.Model.Key, FromProject:true) : null;
        return new(editor, selectedModel, asset, picker.OpenedFiles);
    }

    internal async Task OpenRigCatalogClip(Game game, Actor actor, int offset)
    {
        var choice = new Choice(CharacterRigItem([actor]), game, actor, offset);
        var editor = await PrepareRigSession(choice, CancellationToken.None);
        RunRigSession(new(editor, choice, null));
    }

    private Task<RigWorkshop> PrepareRigSession(Choice choice, CancellationToken token) =>
        PrepareRigSession(choice, token, null);

    private async Task<RigWorkshop> PrepareRigSession(Choice choice, CancellationToken token, MotionProject.Binding? restoring)
    {
        var row = choice.Model;
        var label = row.Label;
        byte[] data;
        RigWorkshop.LevelSource? library = null;
        int clip = -1, joint = -1;
        bool replace = false;
        if (choice is { Actor: { } actor, Edition: { } game })
        {
            if (!LevelMotions.Available)
                throw new InvalidDataException(T("SlyMotionReader.exe ontbreekt. Herstel de Studio-installatie om levelclips te openen.",
                    "SlyMotionReader.exe is missing. Repair the Studio installation to open level clips."));
            // Reuse a selected, already bound clip only for this exact actor, outfit and edition.
            LevelMotions level;
            int ordinal = -1;
            if (restoring != null && await ResolveMotionCatalogSource(game,actor,label,restoring,token) is { } catalog)
            {
                level = catalog;
                data = level.Model;
            }
            else if (restoring == null && activeInstallation == game && AssetTiles.SelectedItem is BrowserItem currentModel && NativeCharacter(currentModel) &&
                CharacterSource(currentModel)?.Identity == actor.Identity && ReadyToEditMotion(currentModel))
            {
                level = levelMotions!;
                data = CurrentRigData(currentModel);
                clip = PhysicalMotion;
                ordinal = selectedMotion == null ? -1 : SelectedRigClipOrdinal;
                joint = (RigJoints.SelectedItem as GltfRig.Joint)?.Node ?? -1;
            }
            else
            {
                automaticCharacterRequest?.Cancel();
                var tile = new BrowserItem(label, actor.Identity, Actor:actor);
                BrowserItem model;
                try { model = await PrepareCharacterPreview(game, tile, actor, token); }
                catch (Exception issue) when (IsCharacterPreviewFailure(issue))
                {
                    if (actor.OutfitId is int outfit && issue.Message.Contains("outfit unavailable", StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException(T($"Outfit {outfit} is hier niet beschikbaar. Kies de levelpose of een andere outfit.",
                            $"Outfit {outfit} is unavailable here. Choose the level pose or another outfit."), issue);
                    throw new InvalidDataException(T("Controleer de Studio-runtime of kies een andere levelpose. ",
                        "Check the Studio runtime or choose another level pose. ") + issue.Message, issue);
                }
                RememberCharacterThumbnail(model);
                var cache = characterCacheRoot;
                level = await Task.Run(async () =>
                {
                    var bytes = await File.ReadAllBytesAsync(model.Value, token);
                    var rig = GltfRig.Read(new MemoryStream(bytes, false));
                    return await LevelMotions.Open(game, actor, bytes, rig, label, cache, token);
                }, token) ?? throw new InvalidDataException(T("Geen levelanimatie gevonden. Kies een ander level of een andere outfit.",
                    "No level animation found. Choose another level or outfit."));
                data = level.Model;
            }
            if (restoring != null && level.ProjectIdentity() != restoring)
                throw new InvalidDataException(T("Het model of skelet wijkt af van het opgeslagen project.",
                    "The model or skeleton differs from the saved project."));
            if (choice.MotionOffset is int offset)
            {
                var match = level.OrdinalForOffset(offset);
                if (match < 0) throw new InvalidDataException(T("De gekozen levelclip is niet meer beschikbaar.",
                    "The selected level clip is no longer available."));
                ordinal = match < level.Embedded ? -1 : match;
                data = ordinal < 0 ? level.Model : await Task.Run(() => level.Decode(match, token), token);
                clip = ordinal < 0 ? match : level.Embedded;
                joint = -1;
            }
            // A pose without embedded clips needs real motion before entering the editor.
            else if (level.Embedded == 0 && ordinal < 0)
            {
                (data, ordinal) = await Task.Run(() => FirstLevelMotion(level, token), token);
                clip = 0;
            }
            var games = installedGames.Where(g => g.Region != game.Region).Append(game).ToArray();
            library = new(level.Rig.Clips, level.Embedded, ordinal, level.Bound, level.Decode,
                new LevelMotions.WorkshopSource(level, games) { DisplayName = label });
            label += $"  ·  {GameLabel(game)}  ·  {actor.World}";
        }
        else if (row.Source == SourceGroup.Sample) data = RigWorkshopSample.Build();
        else if (row is { Source: SourceGroup.Objects, Key: "sample:survey" }) data = ExampleAsset("Survey-Jetpack.glb");
        else
        {
            var model = new BrowserItem(label, row.Key, FromProject:row.Source == SourceGroup.Project);
            if (model.FromProject)
            {
                if (!WorkshopAsset(model)) throw new InvalidDataException(T("Kies een beschikbaar projectmodel.", "Choose an available project model."));
                replace = !CanEditModelBuilderAsset(model.Value);
                data = ReadPortableModel(model);
                if (rigAnimationSource is { FromProject:true } selectedAsset && selectedAsset.Value == model.Value)
                {
                    clip = PhysicalMotion;
                    joint = (RigJoints.SelectedItem as GltfRig.Joint)?.Node ?? -1;
                }
            }
            else if (IsPalObj(model)) data = ReadPortableModel(model);
            else
            {
                token.ThrowIfCancellationRequested();
                await using var stream = new FileStream(row.Key, FileMode.Open, FileAccess.Read, FileShare.Read,
                    4096, FileOptions.Asynchronous | FileOptions.SequentialScan);
                long length = stream.Length;
                if (length is < 1 or > GltfMaterialEdit.MaxDocumentBytes)
                    throw new InvalidDataException(T("Kies een niet-leeg GLB- of glTF-bestand van maximaal 128 MiB.",
                        "Choose a nonempty GLB or glTF file of up to 128 MiB."));
                var file = new byte[(int)length];
                await stream.ReadExactlyAsync(file, token);
                if (stream.Length != length)
                    throw new InvalidDataException(T("Het model is tijdens het laden gewijzigd.", "The model changed while loading."));
                data = IsGltf(model) ? GltfMaterialEdit.EmbedGltf(file,
                    name => GltfModels.ReadSidecar(Path.GetDirectoryName(row.Key)!, name)) : file;
            }
        }
        token.ThrowIfCancellationRequested();
        var editor = new RigWorkshop(data, label, replace, settings.Language == "en", CreateSurfaceBrush, clip, joint,
            levels:library, projectSave:true);
        if (row.Source == SourceGroup.Objects) editor.RememberGlb(row.Key, data);
        return editor;
    }

    private async Task<(byte[] Data, int Ordinal)> FirstLevelMotion(LevelMotions level, CancellationToken token)
    {
        for (int i = 0; i < level.Rig.Clips.Length; ++i)
        {
            token.ThrowIfCancellationRequested();
            try { return (await level.Decode(i, token), i); }
            catch (InvalidDataException error) when (error.Message == "Motion contains no body movement.") { }
        }
        throw new InvalidDataException(T("Dit level heeft geen lichaamsanimaties voor dit model. Kies een ander level.",
            "This level has no body animations for this model. Choose another level."));
    }

    private void RunRigSession(RigSession session)
    {
        while (true)
        {
            var workshop = session.Editor;
            workshop.Owner = this;
            workshop.Icon = Icon;
            RigSession? replacement = null;
            void SwitchTo(RigSession next)
            {
                if (workshop.AcceptSourceChange()) replacement = next;
                else next.Editor.CloseWithoutCommit();
            }
            workshop.EnableSourcePicker(() =>
            {
                if (ChooseRigSession(workshop, session.Choice, session.LocalFiles) is { } next) SwitchTo(next);
            });
            workshop.OpenCatalogClip = async (game, actor, offset) =>
            {
                var choice = new Choice(CharacterRigItem([actor]), game, actor, offset);
                if (await workshop.ResolveCatalogClip(token => PrepareRigSession(choice, token)) is { } next)
                    SwitchTo(new(next, choice, null, session.LocalFiles));
            };
            if (MainWindow.WithAssistant(workshop) == true && !workshop.IsGameMotion)
            {
                StoreWorkshop(workshop, session.Asset);
                if (workshop.SaveWholeProject) Save(false);
            }
            if (replacement == null) return;
            session = replacement;
        }
    }

    // A clicked source tile becomes a local preview tile after extraction. Wait for
    // both the replacement and its own index, then check the actor and edition again.
    private void OpenSelectedRigWorkshop()
    {
        PauseRigPlayback();
        var ticket = ++nativeMotionWorkshopTicket;
        if (current == "assets" && AssetTiles.SelectedItem is BrowserItem selected)
        {
            if (NativeCharacter(selected))
            {
                _ = OpenCharacterWorkshop(selected,ticket);
                return;
            }
            if (WorkshopAsset(selected))
            {
                ShowWorkshop(selected);
                return;
            }
        }
        OpenRigWorkshop();
    }

    private async Task OpenCharacterWorkshop(BrowserItem requested,long ticket)
    {
        var actor = CharacterSource(requested)!;
        var game = activeInstallation;
        bool StillSelected() => ticket == nativeMotionWorkshopTicket && IsVisible && current == "assets" &&
            activeInstallation == game && AssetTiles.SelectedItem is BrowserItem item && NativeCharacter(item) &&
            CharacterSource(item)?.Identity == actor.Identity && guestCancellation == null;
        try
        {
            if (requested.Actor != null || motionIndexRequest != null || motionSampleRequest != null)
                Log(T("De werkplaats opent zodra het personage en de animaties geladen zijn.",
                    "The workshop will open when the character and its animations have loaded."));
            if (requested.Actor != null) await pendingCharacterPreview;
            if (!StillSelected()) return;
            await pendingMotionIndex;
            if (!StillSelected()) return;
            await pendingLevelPreview;
            if (!StillSelected()) return;
            var model = (BrowserItem)AssetTiles.SelectedItem;
            if (CurrentRigChoice() is not { } choice) return;
            if (!WorkshopAsset(model) || !ReadyToEditMotion(model))
            {
                // A failed implicit preview must leave the level and outfit selectors reachable.
                if (ChooseRigSession(this, choice) is { } retry) RunRigSession(retry);
                return;
            }
            var editor = await PrepareRigSession(choice, CancellationToken.None);
            if (!StillSelected()) { editor.CloseWithoutCommit(); return; }
            Try(() => RunRigSession(new(editor, choice, model)));
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) when (IsCharacterPreviewFailure(issue) || RigPreviewError(issue))
        {
            if (StillSelected()) Log(issue.Message,true);
        }
    }

    private bool ReadyToEditMotion(BrowserItem item) => levelMotions is { Bound:true } &&
        motionIndexRequest == null && motionSampleRequest == null &&
        item.Value == rigAnimationSource?.Value && item.CatalogTarget == rigAnimationSource?.CatalogTarget;

    private void ShowWorkshop(BrowserItem source,RigEditSnapshot? edit = null)
    {
        if (NativeCharacter(source) && !ReadyToEditMotion(source))
            throw new InvalidDataException(T("Geen passende spelanimatie voor deze selectie.",
                "No matching game animation for this selection."));
        var data = CurrentRigData(source);
        RigWorkshop.LevelSource? library = null;
        if (source.Value == rigAnimationSource?.Value && source.CatalogTarget == rigAnimationSource.CatalogTarget &&
            levelMotions is { } level)
            library = new(level.Rig.Clips,level.Embedded,selectedMotion == null ? -1 : SelectedRigClipOrdinal,level.Bound,level.Decode,
                new LevelMotions.WorkshopSource(level,installedGames.ToArray()) { DisplayName = source.Label });
        // Keep authored Model Builder sources synchronized with their original GLBs.
        var replace = source is { FromProject: true } && !CanEditModelBuilderAsset(source.Value);
        var workshop = new RigWorkshop(data,source.Label,replace,settings.Language == "en",CreateSurfaceBrush,
            PhysicalMotion,(RigJoints.SelectedItem as GltfRig.Joint)?.Node ?? -1,
            levels:library,projectSave:true)
            { Owner = this, Icon = Icon };
        if (library == null && !source.FromProject) workshop.RememberGlb(source.Value, data);
        if (edit != null) workshop.StageNativeEdit(edit.Data,edit.Clip,edit.Node,edit.Time,edit.Path);
        RunRigSession(new(workshop, CurrentRigChoice(), source));
    }

    private string StoreWorkshop(RigWorkshop workshop,BrowserItem? source)
    {
        var target = workshop.ReplaceProjectModel && source != null ? source : new BrowserItem(workshop.ModelLabel,"");
        var path = StoreModelEdit(target,workshop.Data);
        if (current != "assets")
        {
            Show("assets");
            AssetSource.SelectedIndex = 0;
            BrowserQuery.Clear();
            RefreshBrowser();
            AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == path);
        }
        if (rigPreview != null && rigAnimationSource != null)
        {
            SelectRigClipOrdinal(workshop.ActiveClip);
            RigJoints.SelectedItem = rigPreview.Joints.FirstOrDefault(bone => bone.Node == workshop.ActiveNode);
        }
        Log(T($"Model en animaties in project bijgewerkt · {path} · Bewaar het project met Ctrl+S.",
            $"Model and animations updated in project · {path} · Save the project with Ctrl+S."));
        return path;
    }
}
