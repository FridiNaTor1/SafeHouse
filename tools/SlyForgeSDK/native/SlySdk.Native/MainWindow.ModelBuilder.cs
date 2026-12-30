using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    // The global command creates a model, even if Assets retained a selection.
    // Editing a GLB, a linked vehicle or a sample has its own explicit command.
    private void OpenModelBuilder(object sender, RoutedEventArgs e) =>
        Try(() => OpenModelBuilder(ModelBuilderDocument.Blank(settings.Language == "en")));

    private const string ModelBuilderSourceFolder = "data/ModelBuilder/";

    // A project copy under assets/models/ may share a private asset's basename.
    private static string ModelBuilderSourcePath(string asset) =>
        ModelBuilderSourceFolder + (GuestLibrary.AssetName(asset) ? "mod/" : "") + Path.GetFileNameWithoutExtension(asset) + ".json";

    private bool CanEditModelBuilderAsset(string asset) => project is { } archive
        && archive.Entries.ContainsKey(asset) && (IsLinkedVehicleAsset(asset) || archive.Entries.ContainsKey(ModelBuilderSourcePath(asset)));

    private void AddModelBuilderMenu(ContextMenu menu, BrowserItem model)
    {
        if (!model.FromProject || !CanEditProjectMesh(model.Value)) return;
        AddMenuAction(menu, T("Model bewerken…", "Edit model…"), () => EditProjectMesh(model.Value));
    }

    private void EditModelBuilderAsset(string asset, bool fromScene = false, int? surface = null)
    {
        if (!CanEditModelBuilderAsset(asset) || project is not { } archive) return;
        if (IsLinkedVehicleAsset(asset))
        {
            var tile = this.current == "assets" ? AssetTiles.SelectedItem as BrowserItem : null;
            OpenLocalVehicleModel(tile?.Vehicle != null ? tile : null, surface);
            return;
        }
        var document = ModelBuilderDocument.Read(archive.Entries[ModelBuilderSourcePath(asset)]);
        var current = ArtifactHash(archive.Entries[asset]);
        var canReplace = string.Equals(current, document.ArtifactSha256, StringComparison.OrdinalIgnoreCase);
        if (!canReplace && MessageBox.Show(this,
            T("De GLB is buiten de modelbouwer gewijzigd. Wil je het bouwconcept als nieuwe kopie openen?",
                "The GLB was edited outside the model builder. Open the editable draft as a new copy?"),
            T("Modelbouwer", "Model Builder"), MessageBoxButton.YesNo, MessageBoxImage.Question) != MessageBoxResult.Yes)
            return;
        OpenModelBuilder(document, canReplace ? asset : null, fromScene, surface:surface);
    }

    private void OpenModelBuilder(ModelBuilderDocument initial, string? existingAsset = null, bool fromScene = false,
        ProjectRecovery? recoveredModel = null, int? surface = null)
    {
        var window = new ModelBuilderWindow(initial, settings.Language == "en", ReadEditPng, existingAsset is not null)
        {
            Owner = this, Icon = Icon, FontSize = FontSize, FontFamily = FontFamily, ReadLibrary = ReadModelBuilderLibrary,
            ReadSlyReference = LoadModelBuilderSlyReference, ReadModTextures = ModPngLibrary,
            ValidateProjectModel = existingAsset == null ? null : bytes => ValidateMeshEdit(existingAsset, bytes)
        };
        if (existingAsset == null && recoveredModel == null)
        {
            window.SaveModel.Content = T("Model toevoegen", "Add to project");
            window.SaveModel.ToolTip = T("Voeg een nieuw model toe aan het project. Bestaande modellen blijven behouden. · Ctrl+S",
                "Add a new model to the project. Existing models are kept. · Ctrl+S");
        }
        if (surface is int part) window.ShowSurface(part);
        if (fromScene && existingAsset is null) window.PlaceInScene.IsChecked = true;
        using var recovery = recoveryFolder == null ? null : new ModelDraft(this, window, recoveredModel);
        if (MainWindow.WithAssistant(window) != true || window.SavedGlb is not { } glb || window.SavedDocument is not { } document)
        {
            recovery?.ClosedWithoutSaving();
            return;
        }
        if (recoveredModel != null && IsGuestProject)
        {
            if (!ConfirmClose()) return;
            StartProject(document.Name, Environment.UserName, false, includeSourceExamples: false);
        }
        var asset = CommitBuilderModel(document, glb, existingAsset);
        recovery?.Applied(ModelBuilderSourcePath(asset));
        if (window.AddToScene) PlaceModel(asset, document.Name);
        else ShowEditedMesh(asset, fromScene && existingAsset is not null);
        Log(T($"Model toegepast · {document.Name} · Bewaar het project met Ctrl+S.",
            $"Model applied · {document.Name} · Save the project with Ctrl+S."));
    }

    private void ShowEditedMesh(string asset, bool fromScene)
    {
        if (fromScene)
        {
            DrawScene();
            SetSelection(selected);
        }
        else
        {
            Show("assets");
            if (AssetSource.SelectedIndex != 0) AssetSource.SelectedIndex = 0;
            BrowserQuery.Clear();
            RefreshBrowser();
            AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == asset);
        }
    }

    private ModelBuilderWindow.LibraryItem[] ReadModelBuilderLibrary()
    {
        var result = new List<ModelBuilderWindow.LibraryItem>();
        if (project is { } archive)
        {
            foreach (var asset in ProjectAssetPaths(archive, ".glb").Order(StringComparer.OrdinalIgnoreCase))
            {
                // A linked vehicle's packaged starter is not the local model.
                if (IsLinkedVehicleAsset(asset)) continue;
                var name = Path.GetFileNameWithoutExtension(asset);
                var glb = archive.Entries[asset];
                var source = archive.Entries.GetValueOrDefault(ModelBuilderSourcePath(asset));
                result.Add(new(name, "Project", token =>
                {
                    var draft = EditableModelSource(source, glb);
                    token.ThrowIfCancellationRequested();
                    // A GLB edited elsewhere can differ from the parts the button will add.
                    var bytes = draft != null && !string.Equals(draft.ArtifactSha256, ArtifactHash(glb), StringComparison.OrdinalIgnoreCase)
                        ? draft.BuildGlb() : glb;
                    return Preview(GltfModels.Read(bytes), token, draft);
                }));
            }
        }
        foreach (var item in PersonalObjModels())
            result.Add(new(item.Label, item.Source, token => Preview(LocalPalMeshes.Read(item.Value), token)));
        if (activeInstallation is { } game)
        {
            var library = new List<ModelBuilderWindow.LibraryItem>();
            foreach (var item in GameMeshCatalog(game))
            {
                if (IsPendingPose(item))
                {
                    library.Add(new(item.Label, item.Source, async token =>
                    {
                        var (_, pose) = await TrainerPose(game, item, TrainerIndex(game, token), token);
                        return await Task.Run(() => Preview(ReadGameMesh(pose, false), token), token);
                    }) { Hint = T("Volledig personage. Open Spelmeshes voor animaties.",
                                   "Full character. Open Game meshes for animations.") });
                }
                else library.Add(new(item.Label, item.Source, token => Preview(ReadGameMesh(item, false), token))
                {
                    Hint = item.CatalogTarget == BentleyTrainer
                        ? T("Alleen de jas. Kies Bentley · Levelpose voor het hele personage.",
                            "Jacket only. Choose Bentley · Level pose for the full character.") : null
                });
            }
            if (game.Region == "Europe")
            {
                var textures = new ModelLibraryTextures();
                library.AddRange(LinkedPalObjects(PalWorldCodes(game)).Select(item => new ModelBuilderWindow.LibraryItem(item.Mesh.Label,
                    $"{GameLabel(game)} · {item.World}", token => Preview(textures.Read(item.Mesh.Path, token), token))));
            }
            result.AddRange(library.OrderBy(item => item.Name, StringComparer.OrdinalIgnoreCase)
                .ThenBy(item => item.Source, StringComparer.OrdinalIgnoreCase));
        }
        return result.ToArray();

        static ModelBuilderWindow.LibraryPreview Preview(IReadOnlyList<GltfModels.Part> parts, CancellationToken token,
            ModelBuilderDocument? draft = null)
        {
            var model = new System.Windows.Media.Media3D.Model3DGroup();
            int triangles = 0, textured = 0;
            foreach (var part in parts)
            {
                token.ThrowIfCancellationRequested();
                if (part.Triangles <= 0 || part.Geometry.Bounds.IsEmpty) continue;
                model.Children.Add(GadgetPreviewSurface(part));
                triangles += part.Triangles;
                if (part.BaseColor != null) textured += part.Triangles;
            }
            model.Freeze();
            return new(model, triangles, draft, textured);
        }
    }

    private string CommitBuilderModel(ModelBuilderDocument document, byte[] glb, string? existingAsset = null)
    {
        if (existingAsset != null && IsLinkedVehicleAsset(existingAsset)) throw new InvalidOperationException(LinkedModelHint);
        var authored = document with { ArtifactSha256 = ArtifactHash(glb) };
        var source = authored.Encode();
        EnsureAssetProject();
        var asset = existingAsset ?? FreeModelAsset(document.Name);
        ValidatePrivateAssetEdit(asset, glb);
        RefreshSampleSources(asset, glb, builderEdit: true);
        project!.Entries[asset] = glb;
        project.Entries[ModelBuilderSourcePath(asset)] = source;
        shapes.Remove(asset);
        thumbnails.Remove(asset);
        modified = true;
        return asset;
    }

    // Reserve the GLB and the editable source together, even with a missing GLB or another casing.
    private string FreeModelAsset(string name)
    {
        var occupied = project!.Entries.Keys.ToHashSet(StringComparer.OrdinalIgnoreCase);
        var stem = "assets/models/" + SafeName(name);
        string path = stem + ".glb";
        for (int n = 2; occupied.Contains(path) || occupied.Contains(ModelBuilderSourcePath(path)); ++n)
            path = $"{stem}-{n}.glb";
        return path;
    }

    private void RefreshSampleSources(string asset, byte[] glb, bool builderEdit = false)
    {
        if (builderEdit && IsStandaloneGuestCar(asset))
        {
            if (UpdateGuestCarMounts(glb)) Sync("files/vehicles.json");
            return;
        }
        if (ObjectSamples.Of(project) is not { } sample || ObjectSamples.Model(project!) != asset) return;
        ObjectSamples.Refresh(project!, asset, glb);
        Sync("include/model_parts.hpp");
        if (sample.Road) Sync("files/vehicles.json");

        void Sync(string key)
        {
            if (!scriptDocuments.TryGetValue(key, out var state)) return;
            var value = project!.ReadText(key);
            var buffer = state.Source;
            if (buffer.Text == value) return;
            var previous = loadingCode;
            try
            {
                loadingCode = true;
                buffer.Replace(0, buffer.TextLength, value);
                // Old node indices cannot be restored independently of their model.
                if (key == "include/model_parts.hpp") buffer.UndoStack.ClearAll();
            }
            finally { loadingCode = previous; }
        }
    }

    private static string ArtifactHash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes));
}
