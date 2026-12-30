using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Keep indices 0/1 stable for the texture pack and explorer commands.
    private const int ModelSource = 3;
    private sealed record TextureOwner(string Path, string Label);
    private sealed record TextureUser(int Index, string Label);
    private sealed record TextureUse(string Model, BitmapSource Pixels, TextureUser[] Users, byte[]? OwnedPng = null);
    private string? textureModelPath;
    private string? textureMessage;
    private CancellationTokenSource? textureInventoryRequest;
    private Task pendingTextureInventory = Task.CompletedTask;
    private bool refreshingTextureModels;

    private void ActualTextureSize(object sender, RoutedEventArgs e) => TextureZoom.Value = 1;

    private void FitSelectedTexture(object sender, RoutedEventArgs e)
    {
        if (texture == null || TextureScroll.ActualWidth < 32 || TextureScroll.ActualHeight < 32) return;
        var fit = Math.Min((TextureScroll.ActualWidth - 26) / texture.PixelWidth,
            (TextureScroll.ActualHeight - 26) / texture.PixelHeight);
        TextureZoom.Maximum = Math.Max(3, fit * 1.5);
        TextureZoom.Value = fit;
    }

    private void SelectTextureSource(object sender, RoutedEventArgs e)
    {
        AssetSource.SelectedIndex = sender == OnModelTextures ? ModelSource : sender == ModTextures ? 0 : 1;
    }

    private void TextureModelChanged(object sender, SelectionChangedEventArgs e)
    {
        if (refreshingTextureModels || current != "textures" || AssetSource.SelectedIndex != ModelSource ||
            TextureModel.SelectedValue is not string path) return;
        textureModelPath = path;
        BrowserQuery.Clear();
        RefreshBrowser();
    }

    private string TextureEmptyText()
    {
        if (textureMessage != null) return textureMessage;
        if (BrowserQuery.Text.Trim().Length != 0)
            return T("Geen resultaten. Probeer een andere zoekterm.", "No matches. Try another search.");
        if (AssetSource.SelectedIndex != ModelSource)
            return T("Importeer een PNG om die in je mod te gebruiken.", "Import a PNG to use it in your mod.");
        return TextureModel.SelectedItem == null
            ? T("Voeg eerst een model toe via Meshes.", "Add a model in Meshes first.")
            : T("Dit model gebruikt alleen kleuren. Kies een onderdeel in de modelbouwer en open Materiaal.",
                "This model uses solid colors. Select a part in Model Builder and open Material.");
    }

    private void RefreshTextureInventory()
    {
        var mode = AssetSource.SelectedIndex;
        var modelView = mode == ModelSource;
        textureMessage = null;
        pendingTextureInventory = Task.CompletedTask;
        TextureFit.Content = T("Passend", "Fit");
        GameTextures.Content = T("Spel", "Game");
        OnModelTextures.ToolTip = T("Texturen per model en onderdeel", "Textures by model and part");
        GameTextures.ToolTip = GameAssetChoice.Content;
        ModTextures.ToolTip = T("PNG-bestanden en eigen vervangingen", "Project PNG files and your replacements");
        foreach (var b in new[] { OnModelTextures, ModTextures, GameTextures })
            b.Style = (Style)FindResource(b == (modelView ? OnModelTextures : mode == 0 ? ModTextures : GameTextures)
                ? "Primary" : typeof(Button));
        TextureMappingPanel.Visibility = modelView ? Visibility.Collapsed : Visibility.Visible;
        TextureModel.Visibility = modelView ? Visibility.Visible : Visibility.Collapsed;
        TextureSourceHint.Text = modelView ? T("In gebruik op dit model", "Used on this model")
            : mode == 0 ? T("Eigen PNG’s · gebruik ze via Materiaal", "Your PNGs · assign them in Material")
            : GameAssetChoice.Content.ToString();
        if (BrowsingGameTextures)
        {
            IndexGameTextures();
            return;
        }

        var media = ExplorerMedia().Order(StringComparer.OrdinalIgnoreCase).ToArray();
        if (!modelView)
        {
            foreach (var path in media.Where(IsPng))
                AddTile(TextureLabel(path), path, "Mod", fromProject:true);
            if (project is { } owner) pendingTextureInventory = LoadProjectTextures(owner, media);
            return;
        }

        var models = media.Where(path => path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase))
            .Select(path => new TextureOwner(path, IsLinkedVehicleAsset(path)
                ? $"{project!.Name} · {T("gekoppeld", "linked")}"
                : Path.GetFileName(path))).ToArray();
        refreshingTextureModels = true;
        try
        {
            TextureModel.ItemsSource = models;
            TextureModel.SelectedItem = models.FirstOrDefault(m => m.Path == textureModelPath) ?? models.FirstOrDefault();
            textureModelPath = TextureModel.SelectedValue as string;
            TextureModel.ToolTip = textureModelPath;
            System.Windows.Automation.AutomationProperties.SetName(TextureModel, T("Model kiezen", "Choose model"));
        }
        finally { refreshingTextureModels = false; }
        if (textureModelPath is not { } model || project is not { } archive) return;
        textureMessage = T("Modeltexturen laden…", "Loading model textures…");
        pendingTextureInventory = LoadModelTextures(archive, model);
    }

    private static bool IsPng(string name) => name.EndsWith(".png", StringComparison.OrdinalIgnoreCase);

    private static string TextureLabel(string path)
    {
        var name = Path.GetFileNameWithoutExtension(path);
        return name.Length > 33 && name[^33] == '-' && Guid.TryParseExact(name[^32..], "N", out _) ? name[..^33] : name;
    }

    private IEnumerable<(string Label, byte[] Png)> ModPngLibrary()
    {
        if (project is not { } archive) yield break;
        var selected = current == "textures" ? textureAsset?.Value : null;
        if (selected != null && textureAsset is { Usage.OwnedPng: { } owned })
            yield return (textureAsset.Label, owned);
        foreach (var path in ExplorerMedia().Where(IsPng).OrderByDescending(path => path == selected)
            .ThenBy(path => path, StringComparer.OrdinalIgnoreCase))
            yield return (TextureLabel(path), archive.Entries[path]);
    }

    private IEnumerable<string> EditableTextureModels() =>
        ExplorerMedia().Where(path => path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) && CanEditModelBuilderAsset(path));

    private void ChooseTextureModel(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (textureAsset?.Usage?.OwnedPng == null &&
            (textureAsset is not { FromProject:true } image || project?.Entries.ContainsKey(image.Value) != true)) return;
        var models = EditableTextureModels().ToArray();
        // Preselect the PNG. The author still chooses the part before committing.
        if (models.Length == 1) EditModelBuilderAsset(models[0], surface:0);
        else if (models.Length > 1)
        {
            var menu = new ContextMenu { PlacementTarget = AssignModButton };
            foreach (var path in models)
                AddMenuAction(menu, path, () => EditModelBuilderAsset(path, surface:0));
            menu.IsOpen = true;
        }
    });

    private static BitmapSource PngPixels(byte[] png)
    {
        using var buffer = new MemoryStream(png, false);
        var decoder = new PngBitmapDecoder(buffer, BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.None);
        var frame = decoder.Frames[0];
        if ((long)frame.PixelWidth * frame.PixelHeight > 4_194_304) throw new InvalidDataException("Model texture exceeds 4 MP.");
        var pixels = new CachedBitmap(frame, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        pixels.Freeze();
        return pixels;
    }

    // Only the editable project sources go in the reusable palette. A linked game's
    // body.glb is a fallback and must never be treated as author-supplied artwork.
    private sealed record PaletteModel(string Path, byte[] Body, byte[] Source, bool Linked);
    private sealed record PaletteImage(string Path, TextureUser[] Users, byte[] Png, BitmapSource Pixels);

    private static IEnumerable<(int Index, string Name, byte[] Png)> ProjectParts(PaletteModel model)
    {
        if (model.Linked) return VehicleModelEdits.Textures(model.Source);
        var draft = ModelBuilderDocument.Read(model.Source);
        if (!string.Equals(draft.ArtifactSha256, ArtifactHash(model.Body), StringComparison.OrdinalIgnoreCase))
            return []; // External GLB change. The previous draft can be opened as a separate copy.
        return draft.Parts.Select((part,i) => (part,i)).Where(x => x.part.Png != null)
            .Select(x => (x.i, x.part.Name, x.part.Png!));
    }

    private async Task LoadProjectTextures(ProjectArchive archive, string[] media)
    {
        var models = new List<PaletteModel>();
        foreach (var path in media.Where(p => p.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)))
        {
            var linked = IsLinkedVehicleAsset(path);
            var key = linked ? VehicleModelEdits.PathInProject : ModelBuilderSourcePath(path);
            if (archive.Entries.TryGetValue(key, out var source))
                models.Add(new(path, archive.Entries[path], source, linked));
        }
        if (models.Count == 0) return;
        var loose = media.Where(IsPng).Select(p => archive.Entries[p]).ToArray();
        using var request = new CancellationTokenSource();
        textureInventoryRequest = request;
        var token = request.Token;
        if (loose.Length == 0) textureMessage = T("Modeltexturen laden…", "Loading model textures…");
        try
        {
            await System.Windows.Threading.Dispatcher.Yield();
            var images = new List<PaletteImage>();
            var errors = new List<string>();
            await Task.Run(() =>
            {
                var known = loose.Select(png => GuestWorkspace.Hash(png)).ToHashSet();
                foreach (var model in models)
                {
                    token.ThrowIfCancellationRequested();
                    try
                    {
                        foreach (var group in ProjectParts(model).GroupBy(t => GuestWorkspace.Hash(t.Png)))
                        {
                            token.ThrowIfCancellationRequested();
                            if (!known.Add(group.Key)) continue;
                            var png = group.First().Png;
                            var users = group.Select(t => new TextureUser(t.Index, t.Name)).ToArray();
                            images.Add(new(model.Path, users, png, PngPixels(png)));
                        }
                    }
                    catch (Exception issue) when (issue is not OperationCanceledException)
                    {
                        errors.Add($"{model.Path} · {issue.Message}");
                    }
                }
            }, token);
            if (token.IsCancellationRequested || !ReferenceEquals(archive, project) ||
                current != "textures" || AssetSource.SelectedIndex != 0) return;
            foreach (var issue in errors) Log(issue, true);
            foreach (var image in images)
                AddUsedTexture(image.Path, image.Users, image.Pixels, "Mod", image.Png);
            textureMessage = errors.Count == 0 ? null : T("Zie de console voor onleesbare modellen.", "See the console for unreadable models.");
            if (images.Count > 0 || loose.Length == 0) FilterRows();
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        finally { if (textureInventoryRequest == request) textureInventoryRequest = null; }
    }

    private async Task LoadModelTextures(ProjectArchive archive, string path)
    {
        using var request = new CancellationTokenSource();
        textureInventoryRequest = request;
        var token = request.Token;
        var game = activeInstallation;
        var linked = IsLinkedVehicleAsset(path);
        var model = archive.Entries[path];
        var edits = archive.Entries.GetValueOrDefault(VehicleModelEdits.PathInProject);
        var source = archive.Entries.GetValueOrDefault(SafeHouseVehicleLibrary.ReferencePath);
        var kind = ObjectSamples.Of(archive)?.Kind;
        bool Active() => !token.IsCancellationRequested && ReferenceEquals(project,archive)
            && current == "textures" && AssetSource.SelectedIndex == ModelSource && textureModelPath == path
            && game == activeInstallation && archive.Entries.GetValueOrDefault(path) == model
            && (!linked || (archive.Entries.GetValueOrDefault(VehicleModelEdits.PathInProject) == edits &&
                archive.Entries.GetValueOrDefault(SafeHouseVehicleLibrary.ReferencePath) == source));
        try
        {
            await System.Windows.Threading.Dispatcher.Yield();
            if (!Active()) return;
            if (linked)
            {
                if (game == null || source == null || edits == null) throw new InvalidDataException(ChooseGameFilesTip);
                var images = await Task.Run(async () =>
                {
                    var (original, edited) = await ResolveVehicleEdit(game, source, edits, kind, token);
                    var originals = original.Parts.ToDictionary(p => p.LocalReference!, p => p.Png);
                    var result = new List<(TextureUser[] Users, BitmapSource Pixels, bool Local)>();
                    var textured = edited.Parts.Select((part, i) => (part,i)).Where(x => x.part.Png != null);
                    foreach (var group in textured.GroupBy(x => (Hash:GuestWorkspace.Hash(x.part.Png!),
                        Local:x.part.LocalReference is { } key && x.part.Png.AsSpan().SequenceEqual(originals[key]))))
                    {
                        token.ThrowIfCancellationRequested();
                        result.Add((group.Select(x => new TextureUser(x.i, x.part.Name)).ToArray(),
                            PngPixels(group.First().part.Png!), group.Key.Local));
                    }
                    return result;
                }, token);
                if (!Active()) return;
                foreach (var image in images)
                    AddUsedTexture(path, image.Users, image.Pixels, image.Local ? T("Spel", "Game") : "Mod");
            }
            else
            {
                var parts = await Task.Run(() => GltfModels.Read(model), token);
                if (!Active()) return;
                foreach (var group in parts.Where(p => p.BaseColor != null && p.MaterialIndex != null)
                    .GroupBy(p => p.BaseColor!.SourcePixels))
                {
                    var users = group.DistinctBy(p => p.MaterialIndex).Select(p => new TextureUser(
                        p.MaterialIndex!.Value, p.MaterialName ?? T($"Materiaal {p.MaterialIndex + 1}", $"Material {p.MaterialIndex + 1}"))).ToArray();
                    AddUsedTexture(path, users, group.Key, "GLB");
                }
            }
            textureMessage = null;
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { return; }
        catch (Exception issue)
        {
            if (!Active()) return;
            textureMessage = linked ? T("Controleer de gekoppelde spelversie op Start.", "Check the linked game edition on Start.")
                : T("Kan dit model niet lezen. Zie de console.", "Unable to read this model. See the console.");
            Log(issue.Message, true);
        }
        finally { if (textureInventoryRequest == request) textureInventoryRequest = null; }
        if (Active()) FilterRows();
    }

    private void AddUsedTexture(string path, TextureUser[] users, BitmapSource pixels, string origin, byte[]? ownedPng = null)
    {
        var label = users[0].Label;
        var source = $"{origin} · {pixels.PixelWidth}×{pixels.PixelHeight}";
        browser.Add(new BrowserItem(label, $"{path}#material-{users[0].Index}", Thumbnail:pixels,
            Source:source, Usage:new TextureUse(path, pixels, users, ownedPng)));
    }

    private void ShowModelTextureDetails(BrowserItem item, TextureUse usage)
    {
        TexturePartButton.Content = CanEditModelBuilderAsset(usage.Model)
            ? T("Bewerk onderdeel…", "Edit part…") : T("Naar materiaal", "Open material");
        TextureUsers.ItemsSource = usage.Users;
        TextureUsers.SelectedIndex = 0;
        TextureUsers.ToolTip = item.Description;
        System.Windows.Automation.AutomationProperties.SetName(TextureUsers, T("Gebruikt door", "Used by"));
        InspectorName.Text = item.Label;
        WorkspaceTitle.Text = $"{Path.GetFileName(usage.Model)} · {item.Label}";
        InspectorDetails.Text = item.Source;
        AssetFacts.ItemsSource = new AssetFact[]
        {
            new(T("Onderdelen", "Parts"), usage.Users.Length.ToString()),
            new(T("Pixelformaat", "Pixel format"), usage.Pixels.Format.ToString())
        };
        AssetInspector.Visibility = Visibility.Visible;
    }

    private void GoToTexturePart(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (textureAsset?.Usage is not { } usage || TextureUsers.SelectedItem is not TextureUser user) return;
        if (CanEditModelBuilderAsset(usage.Model)) EditModelBuilderAsset(usage.Model, surface:user.Index);
        else
        {
            PreviewExplorerAsset(usage.Model);
            MaterialSwatches.SelectedItem = MaterialSwatches.Items.OfType<MaterialSwatch>().FirstOrDefault(m => m.Index == user.Index);
        }
    });
}
